/*
*
*	Demon Gaze EXTRA Save Decrypter - (c) 2026 by Bucanero - www.bucanero.com.ar
*
*	Slot saves (DGAZ_xx.SAV / DGAUTO.SAV): "DGS\0" header + LZ payload
*	(16-bit word stream, byte substitution table) protected by a XOR-32 checksum.
*	System save (DGSYS.SAV): plain DSYS records, no compression or checksum.
*
*/

#include "../common/iofile.c"

#define DGS_MAGIC			"DGS\0"
#define DGS_HEADER_SIZE		0x68
#define DGS_COMPRESSED		0x57
#define DGS_RAW_SIZE		0x60
#define DGS_CHECKSUM		0x64

#define DSYS_HEADER_SIZE	0x10

#define LZ_MAX_LEN			127
#define LZ_MAX_DIST			511
#define LZ_CHAIN			48

static const u8 SUB_TABLE[256] = {
	0xDC, 0xE6, 0x72, 0x8F, 0xF4, 0x1E, 0xC9, 0x87, 0x36, 0xD4, 0x81, 0xF2, 0x92, 0xD3, 0xCE, 0xAF,
	0x52, 0xF6, 0x5C, 0xC4, 0x22, 0xBC, 0x27, 0xFB, 0x97, 0xC2, 0xED, 0xCC, 0xB8, 0x65, 0xB0, 0x79,
	0x7F, 0x57, 0x07, 0x3A, 0x0E, 0x5A, 0xB7, 0x02, 0xD9, 0xD8, 0x5D, 0x9D, 0x56, 0xDF, 0x49, 0xAA,
	0x2C, 0xE0, 0xDD, 0x00, 0x1A, 0x94, 0x93, 0x29, 0x59, 0xD6, 0x7A, 0x31, 0xFC, 0x3D, 0xBD, 0x41,
	0x11, 0x80, 0xDE, 0x60, 0xB4, 0x3B, 0x69, 0x06, 0x6C, 0x61, 0xA1, 0x7E, 0xFA, 0x6E, 0xD1, 0xAB,
	0xA2, 0x1F, 0x39, 0x83, 0xEB, 0x66, 0x2A, 0x76, 0xCD, 0xF9, 0x3F, 0x98, 0x99, 0xE5, 0xE9, 0xE7,
	0x45, 0xA0, 0x85, 0x42, 0x10, 0xB6, 0x50, 0xBA, 0xFD, 0x62, 0x96, 0x14, 0x6B, 0x47, 0x15, 0xC6,
	0x18, 0xA8, 0x32, 0xAD, 0x3E, 0x9C, 0x5B, 0x0D, 0x19, 0x35, 0xD7, 0xC7, 0xA9, 0x68, 0x40, 0x13,
	0x75, 0x1C, 0x0F, 0x26, 0xC5, 0xDB, 0xCF, 0x53, 0x6D, 0x4E, 0xAE, 0xA7, 0x7B, 0x4B, 0x0B, 0xE3,
	0x54, 0xC3, 0x3C, 0xAC, 0xB1, 0x90, 0x8E, 0xD5, 0x2E, 0x0A, 0x82, 0xB5, 0x63, 0xEF, 0xBB, 0x7D,
	0x5F, 0x04, 0x73, 0xF8, 0x9B, 0xFE, 0x51, 0x21, 0xA4, 0x8D, 0x37, 0xB3, 0x17, 0x5E, 0x67, 0x77,
	0xB2, 0x05, 0x7C, 0x25, 0xF0, 0x20, 0x23, 0x9A, 0x91, 0xC1, 0x9E, 0x24, 0xF5, 0xBE, 0x0C, 0xF1,
	0x16, 0xA3, 0xD0, 0x4C, 0xE8, 0x28, 0xA6, 0xEE, 0x2D, 0x2B, 0x86, 0x44, 0x89, 0x2F, 0x70, 0xCA,
	0x4D, 0xC8, 0x71, 0xBF, 0x46, 0xEA, 0xD2, 0x12, 0x4A, 0x88, 0x8B, 0xE4, 0x38, 0xC0, 0xF7, 0xA5,
	0x58, 0x9F, 0x84, 0xEC, 0x55, 0xF3, 0x33, 0x09, 0xE2, 0x8C, 0x74, 0x6A, 0xFF, 0x08, 0x30, 0x1D,
	0x78, 0x43, 0x48, 0x4F, 0x34, 0xE1, 0x95, 0xDA, 0xB9, 0x1B, 0x64, 0x8A, 0x01, 0xCB, 0x03, 0x6F,
};

static u8 INV_TABLE[256];


// XOR of little-endian u32 words, floor(len/4) words
u32 xor32(const u8* data, size_t len)
{
	u32 v = 0;

	for (size_t i = 0; i + 4 <= len; i += 4)
		v ^= U_U32_LE(data, i);

	return v;
}

// Returns the decompressed buffer (raw_size bytes), or NULL on error
u8* lz_decompress(const u8* in, size_t in_len, u32* raw_size)
{
	u32 usize, ntokens, t, flag, tok, len, dist;
	size_t nwords, v4 = 4, v5 = 5, pos = 0, start;
	u8* out;

	if (in_len < 8)
		return NULL;

	usize = U_U32_LE(in, 0);
	ntokens = U_U32_LE(in, 4);
	nwords = in_len / 2;

#define WORD(i)	((i) < nwords ? U_U16_LE(in, (i) * 2) : 0)

	if ((out = malloc(usize ? usize : 1)) == NULL)
		return NULL;

	for (t = 0; t < ntokens; t++)
	{
		flag = WORD(v4);
		tok = WORD(v5);

		if (!((flag >> (t & 0xF)) & 1))
		{
			// literal word
			if (pos + 2 > usize)
				goto overflow;
			out[pos++] = SUB_TABLE[tok & 0xFF];
			out[pos++] = SUB_TABLE[(tok >> 8) & 0xFF];
		}
		else if ((len = tok & 0x7F) != 0)
		{
			// back-reference: length and distance in 16-bit words
			dist = tok >> 7;
			if (!dist || (size_t)dist * 2 > pos)
			{
				printf("[!] Invalid back-reference at token %u\n", t);
				free(out);
				return NULL;
			}
			if (pos + len * 2 > usize)
				goto overflow;

			start = pos - dist * 2;
			for (u32 k = 0; k < len * 2; k++)
				out[pos++] = out[start++];
		}

		if ((t + 1) & 0xF)
			v5++;
		else
		{
			v4 = v5 + 1;
			v5 += 2;
		}
	}
#undef WORD

	if (pos != usize)
	{
		printf("[!] Decompressed size mismatch: 0x%zX != 0x%X\n", pos, usize);
		free(out);
		return NULL;
	}

	*raw_size = usize;
	return out;

overflow:
	printf("[!] Decompressed data exceeds declared size (0x%X)\n", usize);
	free(out);
	return NULL;
}

// Returns the compressed stream, or NULL on error
u8* lz_compress(const u8* raw, size_t raw_len, size_t* out_len)
{
	size_t n = raw_len / 2, i, j, k, l, maxl, step, best_len, best_dist;
	size_t ntokens = 0, flag_pos = 0, wpos;
	int32_t *head, *prev;
	u16 *words, value;
	u8* out;

	if (raw_len % 2)
	{
		printf("[!] Payload length must be even (16-bit word stream)\n");
		return NULL;
	}

	words = malloc((n + 1) * sizeof(u16));
	prev = malloc((n + 1) * sizeof(int32_t));
	head = malloc(0x10000 * sizeof(int32_t));
	// worst case: 8 byte header + one flag word every 16 tokens + 1 word per token
	out = malloc(8 + (n + n / 16 + 2) * 2);
	if (!words || !prev || !head || !out)
	{
		free(words); free(prev); free(head); free(out);
		return NULL;
	}

	for (i = 0; i < n; i++)
		words[i] = U_U16_LE(raw, i * 2);
	for (i = 0; i < 0x10000; i++)
		head[i] = -1;

	wpos = 4;	// in 16-bit words, after the 8-byte header
	for (i = 0; i < n; i += step)
	{
		best_len = 0;
		best_dist = 0;
		maxl = (n - i < LZ_MAX_LEN) ? n - i : LZ_MAX_LEN;

		// check the LZ_CHAIN most recent positions holding the same word
		int32_t c = head[words[i]];
		for (int cnt = 0; c >= 0 && cnt < LZ_CHAIN; cnt++, c = prev[c])
		{
			j = (size_t) c;
			if (i - j > LZ_MAX_DIST)
				break;

			for (l = 1; l < maxl && words[j + l] == words[i + l]; l++);

			if (l > best_len)
			{
				best_len = l;
				best_dist = i - j;
				if (l == maxl)
					break;
			}
		}

		if ((ntokens & 0xF) == 0)
		{
			flag_pos = wpos++;
			P_U16_LE(out, flag_pos * 2, 0);
		}

		if (best_len >= 2)
		{
			value = (u16)((best_dist << 7) | best_len);
			P_U16_LE(out, flag_pos * 2, U_U16_LE(out, flag_pos * 2) | (1 << (ntokens & 0xF)));
			step = best_len;
		}
		else
		{
			value = (u16)(INV_TABLE[words[i] & 0xFF] | (INV_TABLE[words[i] >> 8] << 8));
			step = 1;
		}
		P_U16_LE(out, wpos * 2, value);
		wpos++;
		ntokens++;

		for (k = 0; k < step; k++)
		{
			prev[i + k] = head[words[i + k]];
			head[words[i + k]] = (int32_t)(i + k);
		}
	}

	P_U32_LE(out, 0, (u32) raw_len);
	P_U32_LE(out, 4, (u32) ntokens);
	*out_len = wpos * 2;

	free(words);
	free(prev);
	free(head);
	return out;
}

void print_name(const char* label, const u8* str, size_t max)
{
	printf("[*] %s: %.*s\n", label, (int) strnlen((const char*) str, max), str);
}

int is_system_save(const u8* data, size_t size)
{
	u32 rsize;

	if (size < DSYS_HEADER_SIZE || U_U32_LE(data, 0) != DSYS_HEADER_SIZE)
		return 0;

	rsize = U_U32_LE(data, 4);
	return (rsize == 0x70 || rsize == 0x68);
}

int system_info(const u8* data, size_t size)
{
	u32 rsize = U_U32_LE(data, 4);
	int ok = 1;

	printf("[*] System save (DGSYS): record size 0x%X, %zu records\n", rsize, (size - DSYS_HEADER_SIZE) / rsize);
	for (size_t off = DSYS_HEADER_SIZE; off + rsize <= size; off += rsize)
	{
		if (memcmp(data + off, "DSYS", 4) != 0)
			ok = 0;
		printf("    slot %d: %.*s\n", data[off + 4], (int) strnlen((const char*) data + off + 6, 0x18), data + off + 6);
	}
	printf("[*] The system save is not encrypted or compressed, nothing to do.\n\n");

	return ok;
}

int decrypt_data(u8** data, size_t* size)
{
	u32 raw_size, stored, calc;
	u8 *raw, *out;

	if (U_U32_LE(*data, DGS_RAW_SIZE) == 0 && (*data)[DGS_COMPRESSED] == 0)
	{
		printf("[!] File is already decrypted\n");
		return 0;
	}

	stored = U_U32_LE(*data, DGS_CHECKSUM);
	calc = xor32(*data + DGS_HEADER_SIZE, *size - DGS_HEADER_SIZE);
	printf("[*] Stored Checksum: %08X\n", stored);
	printf("[*] Payload Checksum: %08X %s\n", calc, stored == calc ? "(OK)" : "(MISMATCH)");

	raw = lz_decompress(*data + DGS_HEADER_SIZE, *size - DGS_HEADER_SIZE, &raw_size);
	if (!raw)
		return 0;

	if (raw_size != U_U32_LE(*data, DGS_RAW_SIZE))
		printf("[!] Warning: header size 0x%X != stream size 0x%X\n", U_U32_LE(*data, DGS_RAW_SIZE), raw_size);

	// keep the header, mark it as decrypted (no size, no checksum)
	out = malloc(DGS_HEADER_SIZE + raw_size);
	memcpy(out, *data, DGS_HEADER_SIZE);
	memcpy(out + DGS_HEADER_SIZE, raw, raw_size);
	P_U32_LE(out, DGS_RAW_SIZE, 0);
	P_U32_LE(out, DGS_CHECKSUM, 0);
	out[DGS_COMPRESSED] = 0;

	free(raw);
	free(*data);
	*data = out;
	*size = DGS_HEADER_SIZE + raw_size;

	printf("[*] Total Decrypted Size: 0x%zX (%zu bytes)\n", *size, *size);
	printf("[*] Decrypted File Successfully!\n\n");
	return 1;
}

int encrypt_data(u8** data, size_t* size)
{
	size_t raw_size = *size - DGS_HEADER_SIZE, lz_size;
	u8 *lz, *out;
	u32 csum;

	if (U_U32_LE(*data, DGS_RAW_SIZE) != 0 || (*data)[DGS_COMPRESSED] != 0)
	{
		printf("[!] File is already encrypted\n");
		return 0;
	}

	lz = lz_compress(*data + DGS_HEADER_SIZE, raw_size, &lz_size);
	if (!lz)
		return 0;

	csum = xor32(lz, lz_size);

	out = malloc(DGS_HEADER_SIZE + lz_size);
	memcpy(out, *data, DGS_HEADER_SIZE);
	memcpy(out + DGS_HEADER_SIZE, lz, lz_size);
	out[DGS_COMPRESSED] = 1;
	P_U32_LE(out, DGS_RAW_SIZE, (u32) raw_size);
	P_U32_LE(out, DGS_CHECKSUM, csum);

	free(lz);
	free(*data);
	*data = out;
	*size = DGS_HEADER_SIZE + lz_size;

	printf("[*] New Checksum: %08X\n", csum);
	printf("[*] Total Encrypted Size: 0x%zX (%zu bytes)\n", *size, *size);
	printf("[*] Encrypted File Successfully!\n\n");
	return 1;
}

void print_usage(const char* argv0)
{
	printf("USAGE: %s [option] filename\n\n", argv0);
	printf("OPTIONS        Explanation:\n");
	printf(" -d            Decrypt File\n");
	printf(" -e            Encrypt File\n\n");
	printf("Supported files: DGAZ_xx.SAV, DGAUTO.SAV (DGSYS.SAV needs no decryption)\n\n");
	return;
}

int main(int argc, char **argv)
{
	size_t len;
	u8* data;
	char *opt, *bak;
	int ret;

	printf("\nDemon Gaze EXTRA Save Decrypter 0.1.0 - (c) 2026 by Bucanero\n\n");

	if (--argc < 2)
	{
		print_usage(argv[0]);
		return -1;
	}

	opt = argv[1];
	if (*opt++ != '-' || (*opt != 'd' && *opt != 'e'))
	{
		print_usage(argv[0]);
		return -1;
	}

	if (read_buffer(argv[2], &data, &len) != 0)
	{
		printf("[*] Could Not Access The File (%s)\n", argv[2]);
		return -1;
	}

	if (len >= DSYS_HEADER_SIZE && is_system_save(data, len))
	{
		ret = system_info(data, len);
		free(data);
		return ret ? 0 : -1;
	}

	if (len < DGS_HEADER_SIZE || memcmp(data, DGS_MAGIC, 4) != 0)
	{
		printf("[!] Not a Demon Gaze slot save (missing DGS header)\n");
		free(data);
		return -1;
	}

	print_name("Save Name", data + 0x04, 0x18);
	print_name("Location ", data + 0x1C, 0x3A);

	for (int i = 0; i < 256; i++)
		INV_TABLE[SUB_TABLE[i]] = (u8) i;

	// Save a file backup
	asprintf(&bak, "%s.bak", argv[2]);
	write_buffer(bak, data, len);

	if (*opt == 'd')
		ret = decrypt_data(&data, &len);
	else
		ret = encrypt_data(&data, &len);

	if (ret)
		write_buffer(argv[2], data, len);

	free(bak);
	free(data);

	return ret ? 0 : -1;
}
