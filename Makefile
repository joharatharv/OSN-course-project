CC = gcc
CFLAGS = -Wall -Wextra -std=c99 -pthread -g -fPIC -mcmodel=small
SRCDIR = src
INCDIR = include
OBJDIR = obj
BINDIR = bin

# Include directory
INCLUDES = -I$(INCDIR)

# Source files
NM_SOURCES = $(SRCDIR)/name_server.c $(SRCDIR)/common.c $(SRCDIR)/trie.c $(SRCDIR)/logging.c
SS_SOURCES = $(SRCDIR)/storage_server.c $(SRCDIR)/common.c $(SRCDIR)/logging.c
CLIENT_SOURCES = $(SRCDIR)/client.c $(SRCDIR)/common.c $(SRCDIR)/logging.c

# Object files
NM_OBJECTS = $(NM_SOURCES:$(SRCDIR)/%.c=$(OBJDIR)/%.o)
SS_OBJECTS = $(SS_SOURCES:$(SRCDIR)/%.c=$(OBJDIR)/%.o)
CLIENT_OBJECTS = $(CLIENT_SOURCES:$(SRCDIR)/%.c=$(OBJDIR)/%.o)

# Executables
NM_TARGET = $(BINDIR)/name_server
SS_TARGET = $(BINDIR)/storage_server
CLIENT_TARGET = $(BINDIR)/client
MAIN_TARGET = $(BINDIR)/main

# Default target
all: $(NM_TARGET) $(SS_TARGET) $(CLIENT_TARGET) $(MAIN_TARGET)

# Create directories
$(OBJDIR):
	mkdir -p $(OBJDIR)

$(BINDIR):
	mkdir -p $(BINDIR)

# Name Server
$(NM_TARGET): $(NM_OBJECTS) | $(BINDIR)
	$(CC) $(NM_OBJECTS) -o $@ $(CFLAGS)

# Storage Server
$(SS_TARGET): $(SS_OBJECTS) | $(BINDIR)
	$(CC) $(SS_OBJECTS) -o $@ $(CFLAGS)

# Client
$(CLIENT_TARGET): $(CLIENT_OBJECTS) | $(BINDIR)
	$(CC) $(CLIENT_OBJECTS) -o $@ $(CFLAGS)

# Main launcher
$(MAIN_TARGET): main.c | $(BINDIR)
	$(CC) $(CFLAGS) main.c -o $@

# Object file compilation
$(OBJDIR)/%.o: $(SRCDIR)/%.c | $(OBJDIR)
	$(CC) $(CFLAGS) $(INCLUDES) -c $< -o $@

# Clean
clean:
	rm -rf $(OBJDIR) $(BINDIR)

# Create source and include directories
setup:
	mkdir -p $(SRCDIR) $(INCDIR) data logs

.PHONY: all clean setup