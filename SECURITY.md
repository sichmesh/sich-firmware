# Security Policy

## Reporting a vulnerability

Please **do not** report security issues in public issues, pull requests or Discord.

Report them privately through GitHub:

1. Open the [**Security** tab](https://github.com/sichmesh/sich-firmware/security) of this repository.
2. Click **Report a vulnerability**.
3. Describe the issue, how to reproduce it and its possible impact.

Only the maintainers can see the report. We will confirm that we received it, keep you updated while we work on a fix, and credit you when the fix is published — unless you prefer to stay anonymous.

## Scope

This policy covers the SICH firmware and its radio protocol (`docs/sich-packet-v2.md`): encryption, signatures, replay protection, joining, certificates, excluding members, direct messages and the key store on the device.

The protocol can be checked without a device: `tools/sichv2_ref/sichv2.py` is a reference implementation with test vectors, and `tools/run_host_tests.sh` runs the firmware's own code against them on a PC.

## Supported versions

Only the latest release is supported. Install it from [flasher.sichmesh.org](https://flasher.sichmesh.org).
