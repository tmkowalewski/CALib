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

# Optional: mesytec-mvlc (from an mvme installation) for converting *.mvmelst.zip listfiles.
# Built without it if the directory is not found (`make MVLC_DIR=` to disable explicitly).
MVLC_DIR ?= $(HOME)/TUNL/Toolkits/mvme-1.17.99.12-Linux-x64

# Compiler and flags
CXX        := g++
CXXFLAGS   := `root-config --cflags` -I./$(INC_DIR) -I$(TOMLPP_DIR) -fPIC -O2 -Wall -Wextra
LDFLAGS    := `root-config --libs` -lTreePlayer -lboost_program_options -shared
DEBUGFLAGS := -g -O0

# mvme bundles its own copies of many headers (and an old libstdc++). -idirafter searches its include directory only
# after the system/ROOT ones, so none of its bundled headers can shadow them; put the system library directories first
# in the run path for the same reason.
# Exception: mesytec-mvlc must see mvme's own spdlog (with its bundled fmt), not a system spdlog/fmt of another
# version -- mixing the two fails to compile, and libmesytec-mvlc was built against the bundled one. MVLC_SHIM is a
# directory linking only mesytec-mvlc/ and spdlog/ from mvme, searched before the system directories.
MVLC_SHIM := $(OBJ_DIR)/mvlc-include
ifneq ($(wildcard $(MVLC_DIR)/include/mesytec-mvlc/mesytec-mvlc.h),)
    MVLC_CXXFLAGS := -DCALIB_WITH_MVLC -I$(MVLC_SHIM) -idirafter $(MVLC_DIR)/include
    MVLC_LDFLAGS  := -L$(MVLC_DIR)/lib -lmesytec-mvlc -Wl,-rpath,/usr/lib:/usr/lib64:/usr/lib/x86_64-linux-gnu:$(MVLC_DIR)/lib
    LDFLAGS       += $(MVLC_LDFLAGS)
    MVLC_DEPS     := $(MVLC_SHIM)/.stamp
endif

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

# The listfile converter is the only source that sees the mesytec-mvlc headers
$(OBJ_DIR)/CAListfileConverter.o: $(SRC_DIR)/CAListfileConverter.cpp $(wildcard $(INC_DIR)/*.hpp) $(MVLC_DEPS)
	@mkdir -p $(OBJ_DIR)
	$(CXX) $(CXXFLAGS) $(MVLC_CXXFLAGS) -c $< -o $@

$(MVLC_SHIM)/.stamp:
	@mkdir -p $(MVLC_SHIM)
	ln -sfn $(abspath $(MVLC_DIR))/include/mesytec-mvlc $(MVLC_SHIM)/mesytec-mvlc
	ln -sfn $(abspath $(MVLC_DIR))/include/spdlog $(MVLC_SHIM)/spdlog
	@touch $@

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
