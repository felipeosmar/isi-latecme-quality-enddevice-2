CC ?= gcc
PYTHON ?= python3
CFLAGS = -Wall -Wextra -Werror -I../../main/identity -I../../main/alarm -I../../main/fw_report -I.

TESTS = test_device_identity test_alarm_sync test_fw_contract test_fw_sched

all: $(TESTS)
	@for t in $(TESTS); do ./$$t || exit 1; done

test_device_identity: ../../main/identity/device_identity.c ../../main/identity/device_identity.h test_device_identity.c
	$(CC) $(CFLAGS) ../../main/identity/device_identity.c test_device_identity.c -o test_device_identity

test_alarm_sync: ../../main/alarm/alarm_sync.c test_alarm_sync.c ../../main/alarm/alarm_sync.h
	$(CC) $(CFLAGS) ../../main/alarm/alarm_sync.c test_alarm_sync.c -o test_alarm_sync

vetores_contrato.h: vetores_contrato.json gen_vetores.py
	$(PYTHON) gen_vetores.py vetores_contrato.json vetores_contrato.h

test_fw_contract: ../../main/fw_report/fw_contract.c ../../main/fw_report/fw_contract.h test_fw_contract.c vetores_contrato.h
	$(CC) $(CFLAGS) ../../main/fw_report/fw_contract.c test_fw_contract.c -o test_fw_contract

test_fw_sched: ../../main/fw_report/fw_sched.c ../../main/fw_report/fw_sched.h ../../main/fw_report/fw_contract.h test_fw_sched.c
	$(CC) $(CFLAGS) ../../main/fw_report/fw_sched.c test_fw_sched.c -o test_fw_sched

clean:
	rm -f $(TESTS) vetores_contrato.h

.PHONY: all clean
