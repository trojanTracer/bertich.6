#This is the makefile for project 6

CC	= g++
CFLAGS  = -g3 -MMD -MP

TARGET1 = user
TARGET2 = oss

OBJS1	= user.o
OBJS2	= oss.o

all:	$(TARGET1) $(TARGET2)

$(TARGET1):	$(OBJS1)
	$(CC) -o $(TARGET1) $(OBJS1)

$(TARGET2):	$(OBJS2)
	$(CC) -o $(TARGET2) $(OBJS2)

user.o:		user.cpp
	$(CC) $(CFLAGS) -c user.cpp

oss.o:		oss.cpp
	$(CC) $(CFLAGS) -c oss.cpp

clean:
	/bin/rm -f *.o *.d *.txt $(TARGET1) $(TARGET2)

-include $(OBJS1:.o=.d) $(OBJS2:.o=.d)