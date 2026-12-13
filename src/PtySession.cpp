/*****************************************************************/
/* FILE:    PtySession.cpp                                       */
/* PROGRAM: Termaku                                              */
/* DESCR..: Native Haiku/POSIX PTY allocation, /bin/bash spawn   */
/*          with PROMPT_COMMAND OSC 7 & history -a hooks,        */
/*          non-blocking reader thread, resize, and clean exit.  */
/*****************************************************************/

#include "Termaku.h"

#include <Autolock.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <pty.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

PtySession::PtySession()
	:
	fLock("PtySessionLock"),
	fMasterFd(-1),
	fChildPid(-1),
	fReaderThread(-1),
	fStopRequested(false)
{
}

PtySession::~PtySession()
{
	Stop();
}

status_t
PtySession::_CreateBashRcFile(BString& outRcPath)
{
	char tmpl[] = "/tmp/termaku_bashrc_XXXXXX";
	int fd = mkstemp(tmpl);
	if (fd < 0)
		return errno;

	static const char* const kRcScript =
		"# Termaku auto-generated shell integration rcfile\n"
		"if [ -f /etc/profile ]; then . /etc/profile; fi\n"
		"if [ -f \"$HOME/.bashrc\" ]; then . \"$HOME/.bashrc\"; fi\n"
		"__termaku_prompt_cmd() {\n"
		"\thistory -a\n"
		"\tprintf '\\033]7;file://%s\\007' \"$PWD\"\n"
		"}\n"
		"if declare -p PROMPT_COMMAND 2>/dev/null | grep -q 'declare -a'; then\n"
		"\tPROMPT_COMMAND+=(__termaku_prompt_cmd)\n"
		"elif [ -n \"${PROMPT_COMMAND:-}\" ]; then\n"
		"\tPROMPT_COMMAND=\"${PROMPT_COMMAND%;}; __termaku_prompt_cmd\"\n"
		"else\n"
		"\tPROMPT_COMMAND=\"__termaku_prompt_cmd\"\n"
		"fi\n";

	size_t total = strlen(kRcScript);
	size_t written = 0;
	while (written < total) {
		ssize_t n = write(fd, kRcScript + written, total - written);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			close(fd);
			unlink(tmpl);
			return errno;
		}
		written += static_cast<size_t>(n);
	}

	close(fd);
	outRcPath = tmpl;
	return B_OK;
}

status_t
PtySession::Start(const char* workingDir, int cols, int rows,
	const BMessenger& target)
{
	Stop();

	if (cols < 2)
		cols = 80;
	if (rows < 2)
		rows = 24;

	struct winsize ws;
	memset(&ws, 0, sizeof(ws));
	ws.ws_col = static_cast<unsigned short>(cols);
	ws.ws_row = static_cast<unsigned short>(rows);

	int masterFd = -1;
	int slaveFd = -1;
	if (openpty(&masterFd, &slaveFd, NULL, NULL, &ws) != 0)
		return errno != 0 ? errno : B_ERROR;

	// Ensure sane initial termios flags on slave
	struct termios tio;
	if (tcgetattr(slaveFd, &tio) == 0) {
		tio.c_iflag |= ICRNL | IXON;
#ifdef IUTF8
		tio.c_iflag |= IUTF8;
#endif
		tio.c_oflag |= OPOST | ONLCR;
		tio.c_lflag |= ECHO | ECHOE | ECHOK | ICANON | ISIG | IEXTEN;
		tio.c_cc[VERASE] = 0x7f; // DEL backspace expected by modern shells
		tcsetattr(slaveFd, TCSANOW, &tio);
	}

	BString rcPath;
	bool hasRc = (_CreateBashRcFile(rcPath) == B_OK);

	BString startDir = (workingDir != NULL && workingDir[0] != '\0')
		? BString(workingDir) : TermakuUtil::ResolveUserHome();

	pid_t pid = fork();
	if (pid < 0) {
		int err = errno;
		close(masterFd);
		close(slaveFd);
		if (hasRc)
			unlink(rcPath.String());
		return err;
	}

	if (pid == 0) {
		// Child process
		close(masterFd);

		// Reset signal dispositions inherited from GUI app
		signal(SIGINT, SIG_DFL);
		signal(SIGQUIT, SIG_DFL);
		signal(SIGTSTP, SIG_DFL);
		signal(SIGTTIN, SIG_DFL);
		signal(SIGTTOU, SIG_DFL);
		signal(SIGCHLD, SIG_DFL);
		signal(SIGHUP, SIG_DFL);
		signal(SIGPIPE, SIG_DFL);

		if (login_tty(slaveFd) != 0) {
			setsid();
#ifdef TIOCSCTTY
			ioctl(slaveFd, TIOCSCTTY, 0);
#endif
			dup2(slaveFd, STDIN_FILENO);
			dup2(slaveFd, STDOUT_FILENO);
			dup2(slaveFd, STDERR_FILENO);
			if (slaveFd > STDERR_FILENO)
				close(slaveFd);
		}

		if (chdir(startDir.String()) != 0) {
			BString home = TermakuUtil::ResolveUserHome();
			chdir(home.String());
		}

		setenv("TERM", "xterm-256color", 1);
		setenv("COLORTERM", "truecolor", 1);
		setenv("TERMAKU", "1", 1);

		if (hasRc) {
			execl("/bin/bash", "bash", "--rcfile", rcPath.String(), "-i",
				static_cast<char*>(NULL));
		} else {
			execl("/bin/bash", "bash", "-i", static_cast<char*>(NULL));
		}

		_exit(127);
	}

	// Parent process
	close(slaveFd);

	// Set master PTY non-blocking for safe I/O
	int flags = fcntl(masterFd, F_GETFL, 0);
	if (flags >= 0)
		fcntl(masterFd, F_SETFL, flags | O_NONBLOCK);

	{
		BAutolock locker(fLock);
		fMasterFd = masterFd;
		fChildPid = pid;
		fTarget = target;
		fTempRcPath = rcPath;
		fStopRequested = false;

		fReaderThread = spawn_thread(_ReaderThreadEntry, "termaku_pty_reader",
			B_NORMAL_PRIORITY, this);
		if (fReaderThread < 0) {
			status_t err = fReaderThread;
			fMasterFd = -1;
			fChildPid = -1;
			fTempRcPath = "";
			locker.Unlock();

			close(masterFd);
			kill(-pid, SIGHUP);
			waitpid(pid, NULL, 0);
			if (hasRc)
				unlink(rcPath.String());
			return err;
		}
		resume_thread(fReaderThread);
	}

	return B_OK;
}

void
PtySession::Stop()
{
	int masterFd = -1;
	pid_t childPid = -1;
	thread_id readerThread = -1;
	BString rcPath;

	{
		BAutolock locker(fLock);
		fStopRequested = true;
		masterFd = fMasterFd;
		childPid = fChildPid;
		readerThread = fReaderThread;
		rcPath = fTempRcPath;

		fMasterFd = -1;
		fChildPid = -1;
		fReaderThread = -1;
		fTempRcPath = "";
	}

	if (childPid > 0) {
		kill(-childPid, SIGHUP);
		kill(childPid, SIGHUP);
	}

	if (masterFd >= 0)
		close(masterFd);

	if (readerThread >= 0) {
		status_t exitVal = B_OK;
		wait_for_thread(readerThread, &exitVal);
	}

	if (childPid > 0) {
		bool reaped = false;
		for (int i = 0; i < 15; ++i) {
			int st = 0;
			pid_t r = waitpid(childPid, &st, WNOHANG);
			if (r == childPid || (r < 0 && errno == ECHILD)) {
				reaped = true;
				break;
			}
			snooze(15000); // 15 ms
		}
		if (!reaped) {
			kill(-childPid, SIGKILL);
			kill(childPid, SIGKILL);
			waitpid(childPid, NULL, 0);
		}
	}

	if (!rcPath.IsEmpty())
		unlink(rcPath.String());
}

ssize_t
PtySession::Write(const char* data, ssize_t length)
{
	if (data == NULL || length <= 0)
		return 0;

	BAutolock locker(fLock);
	if (fMasterFd < 0)
		return B_FILE_ERROR;
	int fd = fMasterFd;
	locker.Unlock();

	ssize_t totalWritten = 0;
	while (totalWritten < length) {
		ssize_t n = write(fd, data + totalWritten,
			static_cast<size_t>(length - totalWritten));
		if (n > 0) {
			totalWritten += n;
			continue;
		}
		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
			struct pollfd pfd;
			pfd.fd = fd;
			pfd.events = POLLOUT;
			pfd.revents = 0;
			int pr = poll(&pfd, 1, 250);
			if (pr > 0 && (pfd.revents & POLLOUT))
				continue;
			break;
		}
		return totalWritten > 0 ? totalWritten : -1;
	}

	return totalWritten;
}

ssize_t
PtySession::WriteString(const char* text)
{
	if (text == NULL || text[0] == '\0')
		return 0;
	return Write(text, static_cast<ssize_t>(strlen(text)));
}

void
PtySession::Resize(int cols, int rows)
{
	if (cols < 2)
		cols = 2;
	if (rows < 2)
		rows = 2;

	BAutolock locker(fLock);
	if (fMasterFd < 0)
		return;

	struct winsize ws;
	memset(&ws, 0, sizeof(ws));
	ws.ws_col = static_cast<unsigned short>(cols);
	ws.ws_row = static_cast<unsigned short>(rows);
	ioctl(fMasterFd, TIOCSWINSZ, &ws);
}

bool
PtySession::IsRunning() const
{
	BAutolock locker(fLock);
	return fMasterFd >= 0 && fChildPid > 0 && !fStopRequested;
}

int32
PtySession::_ReaderThreadEntry(void* arg)
{
	PtySession* self = static_cast<PtySession*>(arg);
	if (self != NULL)
		self->_ReaderLoop();
	return 0;
}

void
PtySession::_ReaderLoop()
{
	int fd = -1;
	pid_t childPid = -1;
	BMessenger target;

	{
		BAutolock locker(fLock);
		fd = fMasterFd;
		childPid = fChildPid;
		target = fTarget;
	}

	if (fd < 0)
		return;

	char buffer[4096];
	bool childExited = false;

	while (!fStopRequested) {
		struct pollfd pfd;
		pfd.fd = fd;
		pfd.events = POLLIN;
		pfd.revents = 0;

		int pr = poll(&pfd, 1, 100);
		if (fStopRequested)
			break;

		if (pr < 0) {
			if (errno == EINTR)
				continue;
			break;
		}

		if (pr > 0 && (pfd.revents & POLLIN)) {
			while (!fStopRequested) {
				ssize_t n = read(fd, buffer, sizeof(buffer));
				if (n > 0) {
					BMessage msg(MSG_PTY_OUTPUT);
					msg.AddData("data", B_RAW_TYPE, buffer, n);
					target.SendMessage(&msg);
				} else if (n == 0) {
					childExited = true;
					break;
				} else {
					if (errno == EINTR)
						continue;
					if (errno == EAGAIN || errno == EWOULDBLOCK)
						break;
					childExited = true;
					break;
				}
			}
			if (childExited)
				break;
		}

		if (pr > 0 && (pfd.revents & (POLLHUP | POLLERR | POLLNVAL))) {
			// Drain any trailing bytes before exiting
			for (;;) {
				ssize_t n = read(fd, buffer, sizeof(buffer));
				if (n > 0) {
					BMessage msg(MSG_PTY_OUTPUT);
					msg.AddData("data", B_RAW_TYPE, buffer, n);
					target.SendMessage(&msg);
				} else {
					break;
				}
			}
			childExited = true;
			break;
		}

		// Fallback check: on Haiku, verify child process liveness via waitpid
		if (childPid > 0) {
			int st = 0;
			pid_t r = waitpid(childPid, &st, WNOHANG);
			if (r == childPid || (r < 0 && errno == ECHILD)) {
				// Drain remaining output
				for (;;) {
					ssize_t n = read(fd, buffer, sizeof(buffer));
					if (n > 0) {
						BMessage msg(MSG_PTY_OUTPUT);
						msg.AddData("data", B_RAW_TYPE, buffer, n);
						target.SendMessage(&msg);
					} else {
						break;
					}
				}
				childExited = true;
				break;
			}
		}
	}

	if (childExited && !fStopRequested) {
		BMessage exitMsg(MSG_PTY_EXITED);
		target.SendMessage(&exitMsg);
	}
}
