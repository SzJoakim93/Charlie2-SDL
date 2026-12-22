#OBJS specifies which files to compile as part of the project
OBJS = src/main.c src/data_file.c src/tile_art.c src/anim.c src/player.c src/objects.c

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
DATA_TEST_NAME = bin/data_file_test.exe
TILE_TEST_NAME = bin/tile_art_test.exe
OBJECT_ART_TEST_NAME = bin/object_art_test.exe
PLAYER_TEST_NAME = bin/player_test.exe
OBJECTS_TEST_NAME = bin/objects_test.exe

#This is the target that compiles our executable
all : $(OBJS) $(RESOURCE)
	$(CC) $(OBJS) $(RESOURCE) $(COMPILER_FLAGS) $(LINKER_FLAGS) -o $(OBJ_NAME)

test-data-file : tests/data_file_test.c src/data_file.c src/data_file.h
	$(CC) -std=c99 -Wall -Wextra -Werror -Isrc tests/data_file_test.c src/data_file.c -o $(DATA_TEST_NAME)
	$(DATA_TEST_NAME)

test-tile-art : tests/tile_art_test.c src/tile_art.c src/tile_art.h
	$(CC) -std=c99 -Wall -Wextra -Werror -Isrc tests/tile_art_test.c src/tile_art.c -o $(TILE_TEST_NAME)
	$(TILE_TEST_NAME)

test-object-art : tests/object_art_test.c src/object_art.h
	$(CC) -std=c99 -Wall -Wextra -Werror -Isrc tests/object_art_test.c -o $(OBJECT_ART_TEST_NAME)
	$(OBJECT_ART_TEST_NAME)

test-player : tests/player_test.c src/player.c src/player.h src/anim.c src/anim.h src/data_file.c src/data_file.h
	$(CC) -std=c99 -Wall -Wextra -Werror -Isrc tests/player_test.c src/player.c src/anim.c src/data_file.c -o $(PLAYER_TEST_NAME)
	$(PLAYER_TEST_NAME)

test-objects : tests/objects_test.c src/objects.c src/objects.h src/player.c src/player.h src/anim.c src/anim.h src/data_file.c src/data_file.h
	$(CC) -std=c99 -Wall -Wextra -Werror -Isrc tests/objects_test.c src/objects.c src/player.c src/anim.c src/data_file.c -o $(OBJECTS_TEST_NAME)
	$(OBJECTS_TEST_NAME)

test : test-data-file test-tile-art test-object-art test-player test-objects

.PHONY : all test test-data-file test-tile-art test-object-art test-player test-objects
