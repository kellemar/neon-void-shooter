#**************************************************************************************************
#
#   NEON VOID - Makefile
#
#   A survivor-like game built with raylib
#
#**************************************************************************************************

.PHONY: all clean run test

# Define compiler and flags
CC = clang
CFLAGS = -std=c99 -Wall -Wextra -O2

# raylib paths (relative to cool-game/)
RAYLIB_PATH = ./raylib
RAYLIB_SRC = $(RAYLIB_PATH)/src
RAYLIB_LIB = $(RAYLIB_SRC)/libraylib.a

# Library paths
LIB_DIR = lib

# Include paths
INCLUDE_PATHS = -I$(RAYLIB_SRC) -I$(RAYLIB_SRC)/external -I$(LIB_DIR)

# Platform-specific libraries (macOS)
UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Darwin)
    LDFLAGS = -framework CoreVideo -framework IOKit -framework Cocoa -framework GLUT -framework OpenGL
endif
ifeq ($(UNAME_S),Linux)
    LDFLAGS = -lGL -lm -lpthread -ldl -lrt -lX11
endif

# Source files
SRC_DIR = src
SRCS = $(wildcard $(SRC_DIR)/*.c)
OBJS = $(SRCS:.c=.o)

# Library source files (compiled separately to avoid wildcard conflicts)
LIB_SRCS = $(LIB_DIR)/mongoose.c $(LIB_DIR)/qrcodegen.c
LIB_OBJS = $(LIB_SRCS:.c=.o)

# Test files
TEST_DIR = tests
TEST_SRCS = $(TEST_DIR)/test_main.c $(TEST_DIR)/test_utils.c $(TEST_DIR)/test_enemy.c \
            $(TEST_DIR)/test_projectile.c $(TEST_DIR)/test_xp.c $(TEST_DIR)/test_weapon.c \
            $(TEST_DIR)/test_upgrade.c $(TEST_DIR)/test_unlocks.c $(TEST_DIR)/test_leaderboard.c \
            $(TEST_DIR)/test_character.c $(TEST_DIR)/test_achievement.c $(TEST_DIR)/test_coop.c \
            $(TEST_DIR)/test_network.c
TEST_TARGET = test_runner

# Output
TARGET = neon_void

# Build rules
all: $(TARGET)

$(TARGET): $(OBJS) $(LIB_OBJS) $(RAYLIB_LIB)
	$(CC) $(CFLAGS) $(OBJS) $(LIB_OBJS) $(RAYLIB_LIB) $(LDFLAGS) -o $@

$(SRC_DIR)/%.o: $(SRC_DIR)/%.c
	$(CC) $(CFLAGS) $(INCLUDE_PATHS) -c $< -o $@

# network.c needs mongoose but must NOT include raylib/src/external (dirent.h conflict)
$(SRC_DIR)/network.o: $(SRC_DIR)/network.c
	$(CC) $(CFLAGS) -I$(RAYLIB_SRC) -I$(LIB_DIR) -c $< -o $@

$(LIB_DIR)/%.o: $(LIB_DIR)/%.c
	$(CC) -std=c99 -O2 -I$(LIB_DIR) -c $< -o $@

$(RAYLIB_LIB):
	@echo "Building raylib library..."
	$(MAKE) -C $(RAYLIB_SRC)

clean:
	rm -f $(SRC_DIR)/*.o $(LIB_DIR)/*.o $(TARGET) $(TEST_TARGET)

run: $(TARGET)
	./$(TARGET)

# Test target - compiles and runs unit tests without raylib dependency
test: $(SRC_DIR)/utils.c $(TEST_SRCS)
	$(CC) $(CFLAGS) -I$(SRC_DIR) $(SRC_DIR)/utils.c $(TEST_SRCS) -lm -o $(TEST_TARGET)
	./$(TEST_TARGET)
