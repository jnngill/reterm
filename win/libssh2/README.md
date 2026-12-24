# libssh2 1.11.1, patched

The SSH library of the Windows program, from
<https://libssh2.org/download/libssh2-1.11.1.tar.gz>
(SHA-256 `d9ec76cbe34db98eec3539fe2c899d26b0c837cb3eb466a56b0f109cabf658f7`). Only
`include/`, `src/` and `COPYING` are here, without the parts for OpenSSL, libgcrypt,
mbedTLS and OS/400: this program uses the encryption that is part of Windows (WinCNG).

All files in `patches/` are applied already:

- `CVE-*`: security fixes made after 1.11.1, as vcpkg and the libssh2 project publish them.
- `reterm-wincng.patch`: ours, for `src/wincng.c`. Without it about one connection in 256
  failed, and half of those that agree keys with P-521, because numbers that begin with a
  zero byte were hashed with that byte. Private keys with such a number were refused.
  And a host could send a signature longer than the buffer it was copied to.

Keep `COPYING` with every copy of the program: it is the licence of this library.
