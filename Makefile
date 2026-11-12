#OBJS specifies which files to compile as part of the project
OBJS = src/main.c

#CC specifies which compiler we're using
CC = gcc

#COMPILER_FLAGS specifies the additional compilation options we're using
# -w suppresses all warnings
COMPILER_FLAGS = -w -g -std=c99 -DUSE_SDL=1

#LINKER_FLAGS specifies the libraries we're linking against

ifeq ($(OS),Windows_NT)
	LINKER_FLAGS = -mwindows -lMingw32 -lSDLmain -lSDL
else
	LINKER_FLAGS = -lSDL
endif

#OBJ_NAME specifies the name of our exectuable
OBJ_NAME = bin/Charlie2-SDL

#This is the target that compiles our executable
all : $(OBJS) $(RESOURCE)
	$(CC) $(OBJS) $(RESOURCE) $(COMPILER_FLAGS) $(LINKER_FLAGS) -o $(OBJ_NAME)
