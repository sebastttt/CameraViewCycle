CC ?= clang
CFLAGS ?= -shared -O2 -Wall -Wextra -Werror
LIBS := -lpsapi -luser32
TARGET := dist/CameraViewCycle.asi
SRC := src/CameraViewCycle.c

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(SRC)
	@mkdir -p dist
	$(CC) $(CFLAGS) -o $@ $< $(LIBS)

clean:
	@rm -rf dist
