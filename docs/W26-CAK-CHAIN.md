# W26-CAK-CHAIN: WWE 2K23 `.cak` TOC read chain, fully decoded

Status: **FORMULA-TERMINATED** (end of file). Evidence: raw-exe disassembly (every VA below quotes real
instruction bytes) + **unicorn emulation of the real exe code** (ground truth, stronger than decompile) +
**byte-proven against the real `bakedfile00.cak`**: every section decrypt returns exactly the CRC stored
in the header. Builds on `W26-PORT-FEASIBILITY.md` section 9-13 (section 9 "encoded header" and section 11 "memset" readings
remain retracted).

Game file: `C:/Program Files (x86)/Steam/steamapps/common/WWE 2K23/bakedfile00.cak` (5,368,612,478 bytes).
Known header bytes: `46 44 49 52 08 07 00 81 ...` (`FDIR`, ver 08 07, flag 0x81). 2K26 uses `09 09 00 85`.

---

## 0. THE FORMULA (TL;DR)

```
TOC BLOB file offset = 0            (blob = file[0 .. blob_size); header and blob are the same leading bytes)
TOC BLOB size        = u32 @ decrypted(hdr+0x54)      (bakedfile00.cak: 0x45089d = 4,524,189 bytes)
key                   = FUN_1402996e0(basename, hdr[4], hdr[5])   (= 0x21d40e0a for 'bakedfile00.cak', 08 07)
transform            = FUN_140299280(buf, size, 0, key, 0,0,0,0); mode-0 chained-XOR, returns ~CRC32C
Oodle                = NOT used on the TOC (only per-file payload chunks / TOC_A/B inner images, via 0x1402a1f30)
```

Python-mode-0 port (byte-identical to emulated exe code: validated on header + all 5 sections):

```python
def decrypt_mode0(buf, key):            # FUN_140299280, mode byte = 0
    out = bytearray(buf); k = key & 0xFFFFFFFF; i = 0
    for _ in range(len(out) >> 3):      # 8-byte blocks
        c0 = int.from_bytes(out[i:i+4],'little'); c1 = int.from_bytes(out[i+4:i+8],'little')
        out[i:i+4]   = (c0 ^ k).to_bytes(4,'little')      # p0 = c0 ^ K
        out[i+4:i+8] = (c1 ^ c0).to_bytes(4,'little')     # p1 = c1 ^ c0  (chained with pre-decrypt c0)
        k = c1                                            # K' = c1  (next key = pre-decrypt c1)
        i += 8
    while i < len(out):                                    # tail: byte-wise
        out[i] ^= k & 0xFF; i += 1
    return out, ~crc32c(out) & 0xFFFFFFFF   # CRC-32C (Castagnoli, SSE4.2 poly 0x82F63B78), init 0xFFFFFFFF
```

**Proof (real file, key 0x21d40e0a):** decrypted `hdr[8..0x58)` satisfies both parser consistency checks
exactly: `u32@+0x10 (0x1cea8) == u32@+0x0C (0x268e)*12` and `u32@+0x1C (0xad808) == u32@+0x08 (0xe756)*12`;
and all five section decrypts return exactly the stored CRCs (table in section 4). First file entry's payload offset
= 0x45089d == blob size (file data begins immediately after the TOC blob).

---

## 1. The read chain: `FUN_140281df0` hop map (every hop: VA + instruction bytes)

| # | VA | bytes | instruction | meaning |
|---|----|-------|-------------|---------|
| 1 | `0x140281e75` | `48 8d 55 b7` | `lea rdx,[rbp-0x49]` | header buf at rbp-0x49 (0x58 bytes) |
| 2 | `0x140281e7c` | `ff 10` | `call [rax]` | stream vt[0] **read(hdr, 0x58)** -> rdi |
| 3 | `0x140281e88` | `e8 53 78 01 00` | `call 0x1402996e0` | **name-key derivation** -> r13d |
| 4 | `0x140281e90` | `48 83 ff 58` | `cmp rdi,0x58` | short read -> exit 3 |
| 5 | `0x140281ea5` | `81 f9 00 00 00 52` | `cmp ecx,0x52000000` | magic `FDIR` |
| 6 | `0x140281eb9` | `81 f9 00 00 49 00` | `cmp ecx,0x49_0000` | |
| 7 | `0x140281ecc` | `3d 00 44 00 00` | `cmp eax,0x4400` | |
| 8 | `0x140281ed7` | `80 fa 46` | `cmp dl,0x46` | `F`: magic mismatch -> exit 2 |
| 9 | `0x140281ee4` / `0x140281ef4` | *(byte compares vs `0x142d75c1c`/`0x142d75c1d`)* | `cmp [hdr+4]/[hdr+5], globals` | version gate (globals = 08 07 for 2K23) |
| 10 | `0x140281f0e` | `ff 50 28` | `call [rax+0x28]` | stream vt+0x28 **(stream,0,0,0)** = Seek/rewind **to file offset 0**: proves blob starts at 0 |
| 11 | `0x140281f17` | `79 26` | `jns 0x140281f3f` | `hdr+7` bit7 (0x81) = "metadata encrypted" gate |
| 12 | `0x140281f36` | `e8 45 73 01 00` | `call 0x140299280` | **decrypt(hdr+8, 0x50, 0, key, 0,0,0,0)** |
| 13 | `0x140281f3f-63` | | consistency | `+0x10 == +0x0C*12` and `+0x1C == +0x08*12` (both pass on real file); fail -> exit `(flags>>7)+2` |
| 14 | `0x140281f73` | `48 63 7d 0b` | `movsxd rdi,dword [rbp+0xb]` | **rdi = u32@hdr+0x54 = BLOB SIZE** |
| 15 | `0x140281f77` | | `call 0x14027e0c0` | buffer-owner obj -> r14 |
| 16 | `0x140281fd4` | `ff 55 97` | `call [rbp-0x69]` | owner alloc -> buffer ptr |
| 17 | `0x140281fe9` | `41 ff d1` | `call r9` | **read(blob_buf, rdi)**: the whole TOC blob |
| 18 | `0x140281ff1` | `48 3b c7` | `cmp rax,rdi` | short read -> exit 3 |
| 19 | `0x140282024` | `41 80 7e 07 00` | `cmp byte [r14+7],0` / `jge` | blob sub-header flag (= file[7] = 0x81) |
| 20 | `0x140282048` | `e8 33 72 01 00` | `call 0x140299280` | decrypt(blob+8, 0x50, 0, key): same bytes, second copy |
| 21 | `0x140282065-6c` | | `(blob+7)&0x7f` dispatch vs 0 / 5 | container type |
| 22 | `0x140282128` | | `call 0x1402831a0` | container ctor |
| 23 | `0x14028215d` | `e8 2e cc ff ff` | `call 0x14027ed90` | **TOC parser** |

Exit codes: 0 ok ,  1 null stream ,  2 magic/version ,  `(flags>>7)+2` consistency ,  3 short read.

Header-decrypt call-site args (proves the stack-arg convention used everywhere):
```
0x140281f19 44 88 7c 24 38  mov byte [rsp+0x38], r15b   ; 0
0x140281f1e 44 88 7c 24 30  mov byte [rsp+0x30], r15b   ; 0
0x140281f23 4c 89 7c 24 28  mov qword [rsp+0x28], r15   ; 0
0x140281f28 45 8b cd        mov r9d, r13d               ; key
0x140281f2b 45 33 c0        xor r8d, r8d                ; start = 0
0x140281f2e 41 8d 57 50     lea edx, [r15+0x50]         ; size = 0x50
0x140281f32 48 8d 4d bf     lea rcx, [rbp-0x41]         ; hdr+8
0x140281f36 e8 45 73 01 00  call 0x140299280
```
Callee maps (after `push rbx; sub rsp,0x20`): `[rsp+0x58]`=arg6 (r10), window-flag byte `[rsp+0x60]`=arg7,
mode byte `[rsp+0x68]`=arg8. For the TOC path all are 0 -> **mode 0**.

Blob@offset-0 model, proven three ways: (a) vt+0x28 = rewind-to-0 (hop 10); the "header read" and "blob
read" are two reads of the same leading bytes; (b) pool offset+size (0x2e166a+0x16f233=0x45089d) balances
the blob size **from file offset 0** exactly; (c) native path requires blob[4..5] (== file[4..5] = 08 07) to
match the version globals; a blob starting at 0x58 would read file[0x5C/0x5D]=`46 6d` -> version-mismatch.

---

## 2. `FUN_140299280`: the cipher (point 3, full decode)

Prologue & window (bytes quoted in section 1 convention):
```
0x140299280 40 53            push rbx
0x140299282 48 83 ec 20      sub rsp, 0x20
0x140299295 4c 8b 54 24 58   mov r10, [rsp+0x58]        ; arg6 (window src, 0 for TOC)
0x14029929d 41 8b d8         mov ebx, r8d               ; start
0x1402992a0 48 8b c1         mov rax, rcx               ; buf
0x1402992c6 bf 00 01 00 00   mov edi, 0x100
0x1402992cb 3b df             cmp ebx, edi
0x1402992cd 0f 83 60 01 00 00 jae 0x140299433           ; start >= 0x100 -> no-op, return crc
0x1402992d3 2b fb             sub edi, ebx              ; window = 0x100 - start
0x1402992d5 44 38 5c 24 60   cmp byte [rsp+0x60], r11b  ; window flag
0x1402992dc 3b d7 / 0f 42 fa  cmp edx, edi / cmovb edi, edx   ; clamp size to window
```

Mode dispatch (`0x1402992e5 0f b6 54 24 68 movzx edx,[rsp+0x68]`): **0** -> `0x1402993c2` (TOC path);
**1** -> `0x140299383`; **2** -> `0x140299330`; other -> return.

### Mode 0: the TOC path (`0x1402993c2`, byte-verified + emulated + Python-ported)
```
0x1402993c2 8b cf             mov ecx, edi              ; size
0x1402993c4 49 c7 c3 ff..    mov r11, -1               ; CRC32C init 0xFFFFFFFF
0x1402993cb c1 e9 03         shr ecx, 3                 ; qword count
0x1402993e0 8b 10             mov edx, [rax]            ; c0
0x1402993e2 8b ca             mov ecx, edx
0x1402993e4 41 33 c9         xor ecx, r9d               ; p0 = c0 ^ K
0x1402993e7 44 8b 48 04      mov r9d, [rax+4]           ; c1  (becomes next K)
0x1402993eb 89 08             mov [rax], ecx
0x1402993ed 41 8b c9         mov ecx, r9d
0x1402993f0 33 ca             xor ecx, edx               ; p1 = c1 ^ c0 (pre-decrypt c0!)
0x1402993f2 89 48 04         mov [rax+4], ecx
0x1402993f5 48 8b 08         mov rcx, [rax]             ; decrypted qword
0x1402993f8 48 83 c0 08      add rax, 8
0x1402993fc f2 4c 0f 38 f1 d9 crc32 r11, rcx            ; CRC-32C over DECRYPTED data
0x140299402 49 83 e8 01      sub r8, 1 / jne -> 0x1402993e0
0x140299408 83 e7 07         and edi, 7                 ; tail
0x140299410 0f b6 10         movzx edx, byte [rax]
0x14029941a 41 32 c9         xor cl, r9b                ; p = c ^ K_lo
0x140299421 88 48 ff         mov [rax-1], cl
0x140299424 f2 44 0f 38 f0 d9 crc32 r11d, cl
0x140299430 41 f7 d3         not r11d                   ; final ~crc
0x140299438 41 8b c3         mov eax, r11d              ; RETURN = ~CRC32C(plaintext)
```
Semantics: a chained-XOR stream cipher where each 8-byte block's key is the **previous block's second
ciphertext dword** (name key as IV), plus a running CRC-32C checksum of the plaintext returned to the
caller (the parser compares it to the header's stored CRCs).

### Mode 1: 4-byte rolling-key XOR (`0x140299383`)
```
0x1402993a0 8b cb             mov ecx, ebx              ; position
0x1402993a6 83 e1 03         and ecx, 3
0x1402993a9 0f b6 d3         movzx edx, bl
0x1402993ae 02 14 0c         add dl, [rsp+rcx]          ; key byte from 4-byte table at rsp
0x1402993b1 42 32 54 00 ff    xor dl, [rax+r8-1]
0x1402993b6 41 88 50 ff      mov [r8-1], dl
```

### Mode 2: position-rotated chain (`0x140299330`; used by the string-cipher path)
```
0x140299330 44 0f b6 04 30   movzx r8d, byte [rax+rsi]
0x140299335 44 8d 14 2b      lea r10d, [rbx+rbp]        ; position terms
0x140299343 83 e2 03 / 80 e1 07  and edx,3 / and cl,7  ; lane + rotate
0x14029934d 80 f1 0d         xor cl, 0xd               ; rot = (pos-1)&7 ^ 0xd
0x140299354 41 d2 c8         ror r8b, cl
0x14029935a 44 02 14 14      add r10b, [rsp+rdx]       ; key stream from rsp table
0x140299362 45 32 c2         xor r8b, r10b
0x140299369 41 d2 c0         rol r8b, cl'               ; counter-rotate
0x14029936c 44 88 46 ff      mov [rsi-1], r8b
```

`FUN_140299130` (string recode, same family): per-byte `crc32` + `ror/xor` keyed by the 16-bit version
global (`0x142d75c1c/1d`) and a mode byte; used on the writer path and the version-mismatch path.

---

## 3. `FUN_1402996e0`: name-key derivation (how 0x21d40e0a is born)

Input: cak **basename** (strrchr via IAT `0x14297da48` -> `VCRUNTIME140!strrchr`) + header bytes 4/5.

1. `FUN_14026d150` appends `'%s%02d%02d'` (fmt @ `0x142d800a8`, call @ `0x140299760`) with (basename, hdr[4], hdr[5])
   -> `'bakedfile00.cak0807'`; result string gets flag `|= 0x20000000`.
2. SSE2/scalar lowercase (`vpcmpistri 0x44` @ `0x1402997c4`).
3. `FUN_140299460` zigzag-deinterleave with `^0x32` per byte (bounce index walks 0<->size-1, `neg eax` at
   each wall; `xor r8b,0x32` @ `0x140299498/0x1402994bc/0x1402994e0`) -> 128-byte state.
4. RNG (ChaCha20, below) XORs 0x80 bytes.
5. `FUN_140298c00(state, 0x80, seed=state[0], out16)`: 4-lane CRC-32C mixing (see below).
6. Fold `state[0] ^= ~out1 ^ ~out3 ^ out0 ^ out2` (`0x14029989d-0x1402998ca`) + forward diff-cascade
   `state[i] ^= state[i-1]` (32 dwords) interleaved with a CRC32C chain (rdi=-1, 16 qword crc32 calls).
7. RNG **re-init** (`FUN_1402a1e60` @ `0x140299a37` -> counter reset) then XOR state[0..0x40).
8. `FUN_140298c00(state, 0x80, seed=~crc, out)` -> final `eax = ~out0 ^ ~out2 ^ out1 ^ out3`
   (`0x140299a87-0x140299a99`) = **0x21d40e0a** (emulated end-to-end from the real exe code).

### RNG = ChaCha20 (byte-verified)
Rotations 16/12/8/7 (`0x1402a1bb5/0x1402a1bc3/0x1402a1bd0/0x1402a1be0`), 10 double-rounds
(`mov qword [rsp+0x60], 0xa` @ `0x1402a1b89`), state: sigma @obj+0x50, key @obj+0x60, 64-bit counter
@obj+0x80 (post-inc `lea eax,[r8+1]` @ `0x1402a1e2d`), nonce @obj+0x88; keystream at obj+0..0x3f
(workstate + add-back of origstate, `0x1402a1d70-0x1402a1e2a`). Init `FUN_1402a1e60`:
memset(obj,0,0x90); obj+0x40=0x40 (consumed index -> block gen on first byte). **Round-2 quirk:** step 7
re-calls the init -> counter resets -> round-2 first keystream block == round-1's; round 2 XORs only 0x40 bytes.

### Seed pools (static RC4 at CRT-init; constants in-exe; all derived & emulation-validated)
| pool VA | string | seed | xor table |
|---|---|---|---|
| `0x1436d8c40` | `'r-v4WVyWOprRr7Qw9kN0myq5KCXGaaf'` (31 chars + NUL) | 0x2144df1c | dwords 35f595ab be2cb37b edf299c8 09ca727e 4021491c 436f0554 cac89173 00012a24 |
| `0x1436d8c00` | `'xTKmfw_'` (7 + NUL) | 0x8b4d1797 | f3 2b 8d ac aa d9 af |
| `0x1436d8c20` | `'expand 32-byte k'` (16) | 0xae26484b | dwords b54b90f8 6b4b03e9 7a9ec0db 624b64f9 |

RC4 recipe: `S1[i] = (seed >> ((i&7)*8)) & 0xff`; standard KSA with `j += S[i] + S1[i]`; PRGA i from 1;
`out[k] = S[(Si+Sj)&0xff] ^ xor_table[k]`. MSVC `std::string` layout (byte-settled): `+0x00..0x10` SSO
buffer (or heap `char*` AT +0x00), `+0x10` size, `+0x18` cap (15 = SSO).

### `FUN_140298c00`: 4-lane CRC-32C mixer
(rcx=data, rdx=unused, r8d=seed, r9=out16). 4 lanes seeded from param seed + qword constants
`0x63516654 0x68576d5a 0x482b4d62 0x51655468` via imul/add chains (the apparent "obfuscated lane
constants" in `FUN_140298c00` cancel exactly: `ad0(b30(c)) == c`, emulated); main loop 4x(4 crc32 qwords at
stride 0x20) with xor-feedback; ror/imul mixing cascade (rors 0x22 0x25 0x1e 0x24 0x17 0x13 0xd 0x11 0xb
0x1a); qword/dword/word/byte tails; outputs 16 bytes at r9. **All `crc32` instrs = CRC-32C (Castagnoli).**

---

## 4. Decrypted blob metadata (bakedfile00.cak real values: every CRC emulated & matched)

| off | value | meaning | CRC field | CRC (stored = emulated return) |
|---|---|---|---|---|
| +0x08 | 0xe756 | file-entry count (0x1d-stride source) | | |
| +0x0C | 0x268e | hash/name-entry count (12-B entries) | | |
| +0x10 | 0x1cea8 | tbl1 size (== hash-countx12) | +0x14 | 0x7007d659 OK |
| +0x18 | 0x58 | sub-header size | | |
| +0x1C | 0xad808 | tbl2 size (== file-countx12) | +0x20 | 0xacfc0ebc OK |
| +0x24 | 0x1cf00 | **offset tbl2** (= 0x58+tbl1) | | |
| +0x28 | 0x1a34be | file-table size (== countx0x1d) | +0x2c | 0xabb34617 OK |
| +0x30 | 0xca708 | **offset file table** | | |
| +0x34 | 0x73aa4 | section-5 size (name-records data) | +0x38 | 0x4ecc5852 OK |
| +0x3C | 0x26dbc6 | **offset section 5** | | |
| +0x40 | 0x16f233 | string-pool size | +0x44 | 0x3fca3479 OK |
| +0x48 | 0x2e166a | **offset pool** | | |
| +0x4C/+0x50 | 0 | reserved | | |
| +0x54 | 0x45089d | **BLOB SIZE** (= pool off + pool size exactly) | | |

Section order in file: `[0..0x58)` sub-header+encrypted metadata ,  tbl1@0x58 ,  tbl2@0x1cf00 ,
file-table@0xca708 ,  section5@0x26dbc6 ,  pool@0x2e166a ,  end=0x45089d.
The running-offset chain balances to the byte: `0x58+0x1cea8=0x1cf00`, `+0xad808=0xca708`,
`+0x1a34be=0x26dbc6`, `+0x73aa4=0x2e166a`, `+0x16f233=0x45089d`.

First decrypted file entry: `d5 04 06 00 | 00 00 00 00 | 57 01 00 00 | 9d 08 45 00 | ... | 01`; payload
offset **0x0045089d == blob size** (first file starts immediately after the TOC blob).
tbl1/tbl2 entries are 12-byte `{u64 hash, u32 idx}` (e.g. `0x000c9152f76bf21e, 0x305`).

`FUN_14027ed90` (parser) decrypt placement: each section decrypted **in place** with the same mode-0 call
`(section_ptr, size, 0, name_key, 0,0,0,0)` and the returned `~CRC32C` compared to the stored field
(mismatch -> error 3). Order: pool (size +0x40 / CRC +0x44) -> section5 (+0x34/+0x38) -> tbl1 (+0x10/+0x14)
-> file table (+0x28/+0x2c) -> tbl2 (+0x1C/+0x20). If `hdr[4]/hdr[5]` != global version (the 2K26 case in
2K23 code), an extra **per-string, position-keyed decrypt** of pool strings runs via
`FUN_140299280`+`FUN_140299130` (per-string key = the string's own leading u32, `FUN_140299130` keyed by
the version globals): the cross-version read path.

Container objects (decompile-verified, +offsets proven by real values): parser container: +0x00 hash
vector#2 (12 B), +0x18 hash vector#1, +0x60 file-entry vector (0x28-stride), +0x78 pool buffer, +0x80
name-records obj. File-entry loop: 0x1d-stride source {+0,+4,+8,+0xC(u64),+0x14,+0x18,+0x1C(u8->bit15 of
entry+0x22)} -> 0x28-stride entries. Hash tables set hash->entry-index at name-records data
`+0x18 + (hash & 0x7fffffff)*0x20`.

---

## 5. Point 4: `0x1419a47e0-0x1419a4813` and the `0x20000000` flag

**It is not a hash compare.** It is an inline MSVC-style SSO **string copy loop** (the 2K string class):

```
0x1419a47e0 45 0f b6 08     movzx r9d, byte [r8]        ; source byte (src = container+0x20, the cak name)
0x1419a47e7 45 84 c9        test r9b, r9b / je 0x1419a4811   ; stop at NUL
0x1419a47ef 85 c9           test ecx, ecx / je ...        ; stop at 31 chars (edi = 0x20-1 cap)
0x1419a47f6 44 88 4c 05 20  mov byte [rbp+rax+0x20], r9b
0x1419a480d 3b c7           cmp eax, edi / jb 0x1419a47e0
0x1419a4813 88 5c 05 20     mov byte [rbp+rax+0x20], bl ; NUL-terminate at copied count
```
Then the flag write: the classic MSVC "set/clear one bit" idiom:
```
0x1419a4817 8b cb             mov ecx, ebx               ; 0
0x1419a4819 ba 00 00 00 20    mov edx, 0x20000000
0x1419a481e 45 3b c5         cmp r8d, r13d              ; did the source cursor advance past the string base?
0x1419a4821 0f 45 ca         cmovne ecx, edx            ; -> 0x20000000 iff >=1 byte was copied
0x1419a4824-2f ...             or/xor/and/xor dance       ; sets bit 0x20000000 in the string flags dword
```
**`0x20000000` = the 2K-string-class "has content" flag**: set when the copy loop copied at least one
byte (non-empty source), cleared when the source string was empty. Identical convention appears in
`FUN_14026d150`'s append (set on the formatted key string in 2996e0) and the container ctor
`FUN_1402831a0` (same `cmovne`-with-0x20000000 after its 0xff-cap name copy). It is **not** a hash
comparison and not data: it is a string-header flag bit.

## 6. Point 5: `FUN_1419a1f60`, and the caller's `[r14+0x80]`

`FUN_1419a1f60(str, mode, r8=&out_version, r9=&out_records)` is the **dual-slot TOC loader** for
`TOC_A.bin` / `TOC_B.bin` (both are files stored inside the cak; literals @ `lea rax,[rip+0x17c64f1]`
'TOC_A.bin' `0x1419a1fa8` and `[rip+0x17c64db]` 'TOC_B.bin' `0x1419a1fce`). Per slot (0x30-stride array):

```
0x1419a209a e8 ...  call 0x140274590   ; stream open (file from pack)
0x1419a20b7/0x1419a20cc ff 50 20     ; vt+0x20 reads
0x1419a2137 e8 ...  call 0x1402a1f30   ; DECOMPRESS (Oodle) of the inner image
0x1419a215c e8 1f 71 8f fe call 0x140299280   ; DECRYPT (mode-0, key = global 0x142d7c744-loaded)
0x1419a2164 83 3e 01    cmp dword [rsi], 1     ; magic == 1
0x1419a218c e8 ...  call 0x140294d80 / 3b 46 04  ; image hash vs [data+4]
0x1419a2196-a2          ; slot+0x20 = valid, slot+0x18 = data+8, slot+0x24 = version
```
TOC_A/B inner image layout (writer-confirmed below): `{u32 magic=1, u32 hash, u32 version, u32 count,
count x 0x2c-stride entries}` where each entry = `{2K-string name (0x20 SSO + flags), u32, u32, u32 flags}`
(hashes/offsets into the pool, mirrored per node `{+0x10, +0x14}`, flag bit0 from node+0x50).

**It returns** the chosen (active/valid) slot's `TOC_A.bin`/`TOC_B.bin` string-object pointer
(`mov rdi,[rsp+idx*8+0x60]` `0x1419a2240` `48 8b 7c fc 60`; `mov rax, rdi` `0x1419a2260` `48 8b c7`;
ret `0x1419a2285`); via `*r8` it returns the loaded TOC's **version**, and `r9` (when non-null) receives
the parsed records object. The valid slot's entries are applied by `FUN_1419a4ff0(record, entry)` per
0x2c entry (`0x1419a2210-29`: `imul rdx, rax, 0x2c`).

The **caller `0x1419a4760` is the TOC WRITER** (pack-save path): it copies the cak filename (the section 5 loop),
skips if `[rcx+0x60] == 3`, calls `1419a1f60`, then **inverts the slot choice**;
```
0x1419a4844 48 8d 0d ...    lea rcx, ['TOC_A.bin']
0x1419a484b 48 8d 15 ...    lea rdx, ['TOC_B.bin']
0x1419a4852 48 3b c1       cmp rax, rcx
0x1419a4855 48 0f 44 ca    cmove rcx, rdx           ; write the ALTERNATE slot (A<->B atomic update)
```
builds the new image;
```
0x1419a485d 45 6b be 80 00 00 00 2c  imul r15d, [r14+0x80], 0x2c   ; count * stride
0x1419a4865 41 83 c7 10 / cmova edi  ; alloc max(count*0x2c+0x10, 0x40000)
0x1419a4935 ...  mov [rsi+8], eax      ; version = loaded_version + 1
0x1419a4938 41 8b 86 80 00 00 00    mov eax, [r14+0x80] / mov [rsi+0xc], eax   ; count
0x1419a49cd ...  call 0x140294d80 / mov [rsi+4], eax    ; image hash
0x1419a49ef ...  call 0x140299130     ; ENCRYPT (string-cipher, version-keyed)
0x1419a49fa ...  call 0x1402a1f30     ; COMPRESS (Oodle)
```
, and commits it through the pack-manager stream (global `0x1436d1a68` -> `[vt+0x130]`, then
`0x140295b50(2)` handle -> `[vt+0x88]` ... final `[vt+0x18]` write).

**`[r14+0x80]`** (r14 = the writer's editable-container object: name@+0x20, mode@+0x60, entries
std::list @+0x88 sentinel / +0x90 first-node, nodes `{+8 next, +0x10 u32, +0x14 u32, +0x30 name-string,
+0x50 flag}`) is the **count of TOC entries being written**; it sizes the image allocation
(`max(count*0x2c+0x10, 0x40000)` at `0x1419a485d-71`) and fills the image header's count field. It is a
**writer-side count of the overlay/patch TOC**, not one of the read-side blob counts (0xe756/0x268e)
from section 4: the writer-container is a different class from the parser's container.

---

## 7. Reimplementation recipe (validated end-to-end on the real file)

1. Read `file[0..0x58)`. Check magic `FDIR` and `hdr[4..5]` vs the target game version (2K23: 08 07).
2. `key = FUN_1402996e0(basename, hdr[4], hdr[5])`: implement section 3, or shortcut: build
   `lower(basename + '%02d%02d' % (hdr[4], hdr[5]))`, zigzag^0x32 -> 128-B state, then the
   ChaCha20/CRC32C sponge (scratch `keyemu.py` emulates the real code and reproduces 0x21d40e0a).
3. `meta, crc = decrypt_mode0(file[8:0x58], key)`; verify both `n*12` consistency equations.
4. `blob_size = u32@meta+0x4c` (== file offset 0x54); read `file[0:blob_size]`.
5. For each section in section 4: `plain, crc = decrypt_mode0(blob[off:off+size], key)`; assert `crc == stored`.
6. Parse tables: 12-B `{u64 hash, u32 idx}` x2, 0x1d-stride file entries (-> 0x28-stride records),
   name-records (0x20-stride hash-index), length-prefixed string pool.
7. File payloads start at `blob_size`; payload chunks are Oodle-compressed (`0x1402a1f30` family):
   the TOC itself is **never** Oodle-compressed, only ciphered.

Scratch evidence dir: `analysis/scratch/w26/cakchain/` (`emu.py`, `keyemu.py`, `lib.py`, `dec_hdr.bin`,
disasm dumps `f2996e0.txt`, `f298c00.txt`, `f281df0_full.txt`, decompiles `decomp_*.txt`).

## 8. Port-study implications (W26 -> W23)

- 2K26 caks (`09 09 00 85`) fail 2K23's version gate at hop 9 -> the read falls to the version-mismatch
  path: per-string position-keyed `299280`+`299130` recode keyed by the *2K23* globals, i.e. reading a
  2K26 cak under 2K23 code requires porting `2996e0`'s formatted-key input (hdr[4..5] = 09 09 feeds the
  same pipeline) **and** the version-keyed string recode, not just the blob cipher.
- The TOC cipher itself (mode 0) and the section layout are version-agnostic; only the key string input,
  the version globals (`0x142d75c1c/1d` = 08 07 in 2K23), and the pool-string recode are version-bound.

FORMULA-TERMINATED
