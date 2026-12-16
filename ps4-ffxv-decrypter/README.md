# Final Fantasy XV PS4 Save Decrypter

A tool to decrypt and encrypt Final Fantasy XV (CUSA01633) PS4 save-games
(`gameplay/slotN/gameplay0.save`, `gameplay/universal_data.save`).

```
USAGE: ./ps4-ffxv-decrypter [option] filename

OPTIONS        Explanation:
 -d            Decrypt File
 -e            Encrypt File
```

The file is modified in place, and a `.bak` copy of the original is written
next to it. The 53-byte footer is kept in the decrypted file, so it can be
encrypted again.

`system/system_data.save` and `snapshot/snapshotlink.sl` are not encrypted.

### File format

| Offset | Size | Description |
| :--- | :--- | :--- |
| `0x00` | n * 16 | Encrypted body |
| `-0x35` | 16 | AES IV |
| `-0x25` | 16 | Tweak bytes |
| `-0x15` | 4 | Shuffle seed (u32 LE) |
| `-0x11` | 16 | Zero padding |
| `-0x01` | 1 | Type (`0x02`) |

### Encryption

1. AES-192 in PCBC mode (`C[i] = E(P[i] ^ C[i-1] ^ P[i-1])`, with the footer IV)
2. Shuffle the 16-byte blocks: an MT19937 generator, seeded from the footer,
   builds the swap table (`uniform_int_distribution(0, i-1)` for each block `i`)
3. Add `tweak[i & 0xF]` to every byte

Decryption runs the same steps in reverse. The PC version uses the same
format with a different AES key and plain CBC.

### Notes

- The decrypted data starts with a 4-byte value, then the `ebb` serializer
  header (version, zero, data size). The PC game expects the magic `ebb\0` in
  the first 4 bytes. The PS4 files hold a different value there, and this tool
  leaves it unchanged.

### Credits

Based on [FFXVSaveCrypt](https://github.com/Surihix/FFXVSaveCrypt) by Surihix,
and on the PS4 key and PCBC research by jakementai
([issue #1](https://github.com/Surihix/FFXVSaveCrypt/issues/1)).
