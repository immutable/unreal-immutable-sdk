# XKCP (Keccak) sources, vendored unmodified

The eXtended Keccak Code Package by the Keccak Team (https://github.com/XKCP/XKCP), CC0 1.0 (per-file headers).
This is the portable 32-bit bit-interleaved variant ("inplace1600bi" + KeccakSpongeWidth1600), taken byte for byte from
`src/libkeccak-32` of the npm package `keccak@3.0.4` (MIT, `LICENSE.keccak-npm.txt`), which bundles XKCP commit 58b20ec.
That npm package is what viem/ethers-era JS tooling uses for Ethereum's Keccak-256, so we vendor the same code.

Used only through `Private/Keccak.cpp` (`Keccak256`: rate 1088, capacity 512, suffix 0x01, which is Ethereum's
pre-standard padding, not SHA-3's 0x06). Do not edit these files; to update, re-copy from XKCP.
