# Demon Gaze EXTRA Save Decrypter

A tool to decrypt and encrypt Demon Gaze EXTRA (CUSA27746) save-games
(`DGAZ_xx.SAV`, `DGAUTO.SAV`).

```
USAGE: ./demongaze-decrypter [option] filename

OPTIONS        Explanation:
 -d            Decrypt File
 -e            Encrypt File
```

The file is modified in place, and a `.bak` copy of the original is written
next to it.

`DGSYS.SAV` (the system save) is stored as plain records with no compression or
checksum; the tool only lists its records and leaves the file unchanged.

### Slot save format

| Offset | Size | Description |
| :--- | :--- | :--- |
| `0x00` | 4 | Magic `DGS\0` |
| `0x04` | 0x18 | Save name (UTF-8) |
| `0x1C` | 0x3A | Location name (UTF-8) |
| `0x56` | 1 | Version |
| `0x57` | 1 | Compressed flag |
| `0x58` | 8 | Metadata (4 x u16) |
| `0x60` | 4 | Uncompressed size |
| `0x64` | 4 | Checksum |
| `0x68` | ... | LZ compressed payload |

A decrypted file keeps the same `0x68`-byte header followed by the raw data.
The compressed flag, size and checksum are set to zero, and `-e` writes them
back.

### Encryption

The payload is a LZ stream of 16-bit little-endian words:

```
u32 uncompressed size
u32 token count
then groups of: u16 flags, 16 x u16 tokens
```

Bit `n` of the flags word is the type of token `n` in its group:

- `0`: literal word. Each of its two bytes is mapped through a 256-byte
  substitution table.
- `1`: back-reference. Bits `0-6` are the length, bits `7-15` the distance,
  both counted in words.

### Checksum

XOR of all little-endian `u32` words of the compressed payload (from `0x68` to
the end of the file).

### Credits

Format details from the Python `dgs_aio.py` tool, based on the game's
`Il2CppUserAssemblies` code.
