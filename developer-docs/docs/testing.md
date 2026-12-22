# Testing

The unit tests use Unity and ArduinoFake and run on your computer, without a Lockbox. Run them from `software/firmware/`:

```bash
pio test -e test          # all suites but one
pio test -e test_native   # test_idle, which needs its own stand-ins
pio test -e test -f test_break   # one suite
```

The integration tests in `test/test_integration/` (state machine, MQTT dispatch, BLE, HTTP, breaks, hardware) run on a connected Lockbox with a development build and its [local services](https://github.com/researchanddesire/lkbx/blob/main/software/dev/README.md). They turn the motor, so keep the Lockbox open:

```bash
pio test -e development-r8
```

The tools in `software/` and `.github/scripts/` have Python tests. From the repository root:

```bash
python -m unittest discover -s software/scripts -p 'test_*.py'
python -m unittest discover -s software/dev -p 'test_*.py'
python -m unittest discover -s .github/scripts -p 'test_*.py'
```

To add a suite, see [`software/firmware/test/README.md`](https://github.com/researchanddesire/lkbx/blob/main/software/firmware/test/README.md).
