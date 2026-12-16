/*
*
*	Final Fantasy XV PS4 Save Decrypter - (c) 2026 by Bucanero - www.bucanero.com.ar
*
*	File layout:  [ body (n * 16 bytes) ][ footer (53 bytes) ]
*	Footer:       IV (16) | Tweak (16) | MT seed (u32 LE) | 16 x 0x00 | 0x02
*
*	Encryption:   AES-192 PCBC -> block shuffle (MT19937 key stack) -> byte tweak (add)
*
*	Information about the format:
*	- https://github.com/Surihix/FFXVSaveCrypt
*	- https://github.com/Surihix/FFXVSaveCrypt/issues/1 (PS4 key & PCBC chaining by jakementai)
*
*/

#define ECB 1
#define CBC 0
#define CTR 0
#define AES128 0
#define AES192 1
#define AES256 0

#include "../common/iofile.c"
#include "../common/aes.c"

#define FOOTER_SIZE		53
#define FOOTER_IV		0x00
#define FOOTER_TWEAK	0x10
#define FOOTER_SEED		0x20
#define FOOTER_PAD		0x24
#define FOOTER_END		0x34

static const u8 PS4_KEY[24] = {
	0x4B, 0x08, 0xF4, 0x84, 0x08, 0x6C, 0x32, 0xDE, 0x1C, 0x79, 0xC1, 0x17,
	0x60, 0x15, 0x5D, 0xFF, 0x3D, 0x53, 0x09, 0x70, 0x6A, 0xBB, 0xC4, 0x37,
};


// MT19937
typedef struct
{
	u32 mt[624];
	int idx;
} mt19937_t;

static void mt_init(mt19937_t* ctx, u32 seed)
{
	ctx->mt[0] = seed;
	for (int i = 1; i < 624; i++)
		ctx->mt[i] = 1812433253U * (ctx->mt[i-1] ^ (ctx->mt[i-1] >> 30)) + i;
	ctx->idx = 624;
}

static u32 mt_next(mt19937_t* ctx)
{
	u32 y;

	if (ctx->idx >= 624)
	{
		for (int i = 0; i < 624; i++)
		{
			y = (ctx->mt[i] & 0x80000000U) | (ctx->mt[(i + 1) % 624] & 0x7FFFFFFFU);
			ctx->mt[i] = ctx->mt[(i + 397) % 624] ^ (y >> 1) ^ ((y & 1) ? 0x9908B0DFU : 0);
		}
		ctx->idx = 0;
	}

	y = ctx->mt[ctx->idx++];
	y ^= (y >> 11);
	y ^= (y << 7) & 0x9D2C5680U;
	y ^= (y << 15) & 0xEFC60000U;
	y ^= (y >> 18);

	return y;
}

static u32* gen_key_stack(u32 seed, u32 count)
{
	mt19937_t mt;
	u32 v, *ks = calloc(count, sizeof(u32));

	if (!ks)
		return NULL;

	mt_init(&mt, seed);
	for (u32 i = count - 1; i > 1; i--)
	{
		// uniform_int_distribution(0, i-1): reject biased values,
		// unless i is a power of two (0xFFFFFFFF % i == i-1)
		u32 lim = 0xFFFFFFFFU / i;
		u32 rem = 0xFFFFFFFFU % i;

		do {
			v = mt_next(&mt);
		} while (v / i >= lim && rem != i - 1);

		ks[i] = v % i;
	}

	return ks;
}

static void swap_block(u8* data, u32 a, u32 b)
{
	u8 tmp[16];

	memcpy(tmp, data + a * 16, 16);
	memcpy(data + a * 16, data + b * 16, 16);
	memcpy(data + b * 16, tmp, 16);
}

static int shuffle(u8* data, u32 blocks, u32 seed, int decrypt)
{
	u32* ks;

	if (blocks < 2)
		return 1;

	if ((ks = gen_key_stack(seed, blocks)) == NULL)
		return 0;

	if (decrypt)
		for (u32 i = 1; i < blocks; i++)
			swap_block(data, i, ks[i]);
	else
		for (u32 i = blocks - 1; i > 0; i--)
			swap_block(data, i, ks[i]);

	free(ks);
	return 1;
}

// PCBC: P[i] = D(C[i]) ^ C[i-1] ^ P[i-1], with (C[-1] ^ P[-1]) = IV
static void aes_pcbc_decrypt(u8* data, size_t len, const u8* iv)
{
	struct AES_ctx ctx;
	u8 chain[16], cipher[16];

	AES_init_ctx(&ctx, PS4_KEY);
	memcpy(chain, iv, 16);

	for (size_t off = 0; off < len; off += 16)
	{
		memcpy(cipher, data + off, 16);
		AES_ECB_decrypt(&ctx, data + off);

		for (int j = 0; j < 16; j++)
		{
			data[off + j] ^= chain[j];
			chain[j] = cipher[j] ^ data[off + j];
		}
	}
}

// PCBC: C[i] = E(P[i] ^ C[i-1] ^ P[i-1])
static void aes_pcbc_encrypt(u8* data, size_t len, const u8* iv)
{
	struct AES_ctx ctx;
	u8 chain[16], plain[16];

	AES_init_ctx(&ctx, PS4_KEY);
	memcpy(chain, iv, 16);

	for (size_t off = 0; off < len; off += 16)
	{
		memcpy(plain, data + off, 16);
		for (int j = 0; j < 16; j++)
			data[off + j] ^= chain[j];

		AES_ECB_encrypt(&ctx, data + off);

		for (int j = 0; j < 16; j++)
			chain[j] = plain[j] ^ data[off + j];
	}
}

static void apply_tweak(u8* data, size_t len, const u8* tweak, int decrypt)
{
	for (size_t i = 0; i < len; i++)
		data[i] += decrypt ? -tweak[i & 0xF] : tweak[i & 0xF];
}

static int check_footer(const u8* data, size_t len)
{
	const u8* ft;

	if (len <= FOOTER_SIZE || (len - FOOTER_SIZE) % 16)
		return 0;

	ft = data + len - FOOTER_SIZE;
	for (int i = FOOTER_PAD; i < FOOTER_END; i++)
		if (ft[i])
			return 0;

	return (ft[FOOTER_END] == 0x02);
}

// plaintext "ebb" header: u32 magic/hash | u32 version | u32 zero | u32 data size
static int is_decrypted(const u8* data, size_t len)
{
	u32 ver = U_U32_LE(data, 4);
	u32 size = U_U32_LE(data, 12);

	return (ver > 0 && ver < 64 && U_U32_LE(data, 8) == 0 && size > 0 && size <= len - FOOTER_SIZE);
}

static int process_data(u8* data, size_t len, int decrypt)
{
	size_t body_len = len - FOOTER_SIZE;
	const u8* ft = data + body_len;
	u32 seed = U_U32_LE(ft, FOOTER_SEED);

	printf("[*] Body Size   : %zu bytes\n", body_len);
	printf("[*] Shuffle Seed: 0x%08X\n", seed);

	if (decrypt)
	{
		apply_tweak(data, body_len, ft + FOOTER_TWEAK, 1);
		if (!shuffle(data, body_len / 16, seed, 1))
			return 0;
		aes_pcbc_decrypt(data, body_len, ft + FOOTER_IV);
	}
	else
	{
		aes_pcbc_encrypt(data, body_len, ft + FOOTER_IV);
		if (!shuffle(data, body_len / 16, seed, 0))
			return 0;
		apply_tweak(data, body_len, ft + FOOTER_TWEAK, 0);
	}

	printf("[*] %s OK\n", decrypt ? "Decrypted" : "Encrypted");
	return 1;
}

void print_usage(const char* argv0)
{
	printf("USAGE: %s [option] filename\n\n", argv0);
	printf("OPTIONS        Explanation:\n");
	printf(" -d            Decrypt File\n");
	printf(" -e            Encrypt File\n\n");
	return;
}

int main(int argc, char **argv)
{
	size_t len;
	u8* data;
	char *opt, *bak;
	int ret;

	printf("\nFinal Fantasy XV PS4 Save Decrypter 0.1.0 - (c) 2026 by Bucanero\n\n");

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

	if (!check_footer(data, len))
	{
		printf("[!] Not a FFXV encrypted save (invalid footer)\n");
		free(data);
		return -1;
	}

	if (is_decrypted(data, len) == (*opt == 'd'))
	{
		printf("[!] File is already %s\n", (*opt == 'd') ? "decrypted" : "encrypted");
		free(data);
		return -1;
	}

	// Save a file backup
	asprintf(&bak, "%s.bak", argv[2]);
	write_buffer(bak, data, len);

	ret = process_data(data, len, (*opt == 'd'));

	if (ret)
		write_buffer(argv[2], data, len);

	free(bak);
	free(data);

	return ret ? 0 : -1;
}
