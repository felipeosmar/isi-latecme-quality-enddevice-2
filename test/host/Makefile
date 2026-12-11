CC ?= gcc
CFLAGS = -Wall -Wextra -Werror -I../../main/identity

all: test_device_identity
	./test_device_identity

test_device_identity: ../../main/identity/device_identity.c ../../main/identity/device_identity.h test_device_identity.c
	$(CC) $(CFLAGS) ../../main/identity/device_identity.c test_device_identity.c -o test_device_identity

clean:
	rm -f test_device_identity

.PHONY: all clean
