CC ?= gcc
CFLAGS = -Wall -Wextra -Werror -I../../main/identity -I../../main/alarm

TESTS = test_device_identity test_alarm_sync

all: $(TESTS)
	@for t in $(TESTS); do ./$$t || exit 1; done

test_device_identity: ../../main/identity/device_identity.c ../../main/identity/device_identity.h test_device_identity.c
	$(CC) $(CFLAGS) ../../main/identity/device_identity.c test_device_identity.c -o test_device_identity

test_alarm_sync: ../../main/alarm/alarm_sync.c test_alarm_sync.c ../../main/alarm/alarm_sync.h
	$(CC) $(CFLAGS) ../../main/alarm/alarm_sync.c test_alarm_sync.c -o test_alarm_sync

clean:
	rm -f $(TESTS)

.PHONY: all clean
