# LWOS Connection

`make connection-image` builds the dedicated Sessions + NETWORK image.
`make run-connection` starts it with temporary QEMU disk writes and loopback
forwarding. `make test-connection` uses disposable copies, never a real disk.
See [the integration report](../../spec3/02-connection/02-ipv4.md).

The lwip directory contains the unmodified translation units and headers
needed by this configuration from upstream [lwIP 2.2.1](https://github.com/lwip-tcpip/lwip/tree/STABLE-2_2_1_RELEASE).
The SHA256 of the GitHub codeload tar.gz used for this import is
`ce0b7461c0ad9602c376f0bf07c5eb7253b48c7bf66f011c6bf3e2a96731c539`.
Retain [COPYING](lwip/COPYING) with binary redistributions. The experimental
disk includes this text in /SHARE/COPYING.TXT. Additional upstream headers
may be needed if you change lwipopts.h to enable other subsystems.

The port uses one NO_SYS event loop, fixed memory pools, and the existing
RESMAN Ethernet interface. The fourth NET.CFG field selects ECHO or FTP.
FTP also enables echo. Anonymous cleartext FTP is intended only for this
isolated test network. Do not expose the adapter to an untrusted LAN.
