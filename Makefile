# Makefile for CALib project
PROJECT_NAME := CALib

# Directories
SRC_DIR  := src
OBJ_DIR  := obj
LIB_DIR  := lib
BIN_DIR  := bin
INC_DIR  := include
EXM_DIR  := examples

# External header-only dependencies (override on the command line if installed elsewhere)
TOMLPP_DIR ?= $(HOME)/TUNL/Toolkits/tomlplusplus/include

# Compiler and flags
CXX        := g++
CXXFLAGS   := `root-config --cflags` -I./$(INC_DIR) -I$(TOMLPP_DIR) -fPIC -O2 -Wall -Wextra
LDFLAGS    := `root-config --libs` -lTreePlayer -lboost_program_options -shared
DEBUGFLAGS := -g -O0

# Target shared library name
TARGET := $(LIB_DIR)/lib$(PROJECT_NAME).so

# Source and object files
SOURCES  := $(wildcard $(SRC_DIR)/*.cpp)
OBJECTS  := $(patsubst $(SRC_DIR)/%.cpp,$(OBJ_DIR)/%.o,$(SOURCES))

# Example programs (examples/*.cpp -> bin/*)
EXAMPLES := $(patsubst $(EXM_DIR)/%.cpp,$(BIN_DIR)/%,$(wildcard $(EXM_DIR)/*.cpp))

# Default target
all: $(TARGET)

# Debug target
debug: CXXFLAGS += $(DEBUGFLAGS)
debug: clean all

# Link object files into the shared library
$(TARGET): $(OBJECTS)
	@mkdir -p $(LIB_DIR)
	$(CXX) -o $@ $^ $(LDFLAGS)

# Compile source files into object files
$(OBJ_DIR)/%.o: $(SRC_DIR)/%.cpp $(wildcard $(INC_DIR)/*.hpp)
	@mkdir -p $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

# Build the example sorting programs against the local (not installed) library
examples: $(EXAMPLES)

$(BIN_DIR)/%: $(EXM_DIR)/%.cpp $(TARGET)
	@mkdir -p $(BIN_DIR)
	$(CXX) `root-config --cflags` -I./$(INC_DIR) -O2 -Wall -Wextra -o $@ $< \
		-L./$(LIB_DIR) -l$(PROJECT_NAME) -Wl,-rpath,$(abspath $(LIB_DIR)) \
		`root-config --libs` -lTreePlayer -lboost_program_options

install: $(TARGET)
	@mkdir -p ~/.local/lib
	@cp $(TARGET) ~/.local/lib
	@mkdir -p ~/.local/include/${PROJECT_NAME}
	@cp $(INC_DIR)/*.hpp ~/.local/include/${PROJECT_NAME}

uninstall:
	@rm -f ~/.local/lib/lib$(PROJECT_NAME).so
	@rm -rf ~/.local/include/${PROJECT_NAME}

# Clean up build artifacts
clean:
	rm -rf $(OBJ_DIR) $(LIB_DIR) $(BIN_DIR)

.PHONY: all clean debug examples install uninstall
