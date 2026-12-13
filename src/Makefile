#*****************************************************************#
# FILE:    Makefile                                               #
# PROGRAM: Termaku                                                #
# DESCR..: Haiku OS build rules for Termaku.                      #
#                                                                 #
# Build with: make                                                #
# Or directly:                                                    #
#   g++ -std=c++11 -O2 -Wall -Wextra -D_BSD_SOURCE -o Termaku \   #
#       Settings.cpp PtySession.cpp TerminalView.cpp \            #
#       FileBrowserView.cpp SettingsWindows.cpp MainWindow.cpp \  #
#       -lbe -lbsd                                                #
#*****************************************************************#

TARGET   := Termaku
CXX      := g++
CXXFLAGS := -std=c++11 -O2 -Wall -Wextra -D_BSD_SOURCE
LDFLAGS  := -lbe -lbsd -ltranslation

SRCS := \
	Settings.cpp \
	PtySession.cpp \
	TerminalView.cpp \
	FileBrowserView.cpp \
	SettingsWindows.cpp \
	MainWindow.cpp

OBJS := $(SRCS:.cpp=.o)
HDRS := Termaku.h

.PHONY: all clean run

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJS) $(LDFLAGS)

%.o: %.cpp $(HDRS)
	$(CXX) $(CXXFLAGS) -c $< -o $@

run: $(TARGET)
	./$(TARGET) &

clean:
	rm -f $(OBJS) $(TARGET)
