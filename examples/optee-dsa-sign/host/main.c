/*
 * Linux side: passes a SHA-256 hash to the trusted application and writes the
 * signature and the public key in the DER formats that OpenSSL reads.
 */
#include <err.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <tee_client_api.h>

#include <dsa_params.h>
#include <dsa_sign_ta.h>

static void usage(void)
{
	fprintf(stderr,
		"Usage: optee-dsa-sign dsa|ecdsa COMMAND\n"
		"  keygen              create the key in OP-TEE's secure storage\n"
		"  pubkey OUT          write the public key (DER)\n"
		"  sign SHA256HEX OUT  sign a hash, write the signature (DER)\n");
	exit(2);
}

static void invoke(uint32_t cmd, TEEC_Operation *op)
{
	const TEEC_UUID uuid = DSA_SIGN_TA_UUID;
	TEEC_Context ctx;
	TEEC_Session session;
	TEEC_Result res;
	uint32_t origin;

	res = TEEC_InitializeContext(NULL, &ctx);
	if (res)
		errx(1, "cannot connect to OP-TEE: 0x%x", res);

	res = TEEC_OpenSession(&ctx, &session, &uuid, TEEC_LOGIN_PUBLIC, NULL,
			       NULL, &origin);
	if (res)
		errx(1, "cannot open the TA: 0x%x (origin %u)%s", res, origin,
		     res == TEEC_ERROR_ITEM_NOT_FOUND ?
		     ", is it in /lib/optee_armtz?" : "");

	res = TEEC_InvokeCommand(&session, cmd, op, &origin);
	TEEC_CloseSession(&session);
	TEEC_FinalizeContext(&ctx);

	if (res == TEEC_ERROR_ITEM_NOT_FOUND)
		errx(1, "no key yet, run keygen first");
	if (res == TEEC_ERROR_ACCESS_CONFLICT)
		errx(1, "there is a key already, it is not replaced");
	if (res)
		errx(1, "TA command %u failed: 0x%x (origin %u)", cmd, res,
		     origin);
}

/* Minimal DER writer. It fills the buffer from the end to the start, so the
 * length of the content is known when its header is written. */
struct der {
	uint8_t buf[2048];
	size_t pos;
};

static void put(struct der *d, const void *data, size_t len)
{
	if (len > d->pos)
		errx(1, "DER buffer too small");
	d->pos -= len;
	memcpy(d->buf + d->pos, data, len);
}

static void put_byte(struct der *d, uint8_t b)
{
	put(d, &b, 1);
}

/* Header for everything written since the position "end". */
static void put_header(struct der *d, uint8_t tag, size_t end)
{
	size_t len = end - d->pos;

	if (len < 128) {
		put_byte(d, len);
	} else {
		put_byte(d, len);
		if (len > 255)
			put_byte(d, len >> 8);
		put_byte(d, len > 255 ? 0x82 : 0x81);
	}
	put_byte(d, tag);
}

static void put_integer(struct der *d, const uint8_t *data, size_t len)
{
	size_t end = d->pos;

	while (len > 1 && !*data) {
		data++;
		len--;
	}
	put(d, data, len);
	if (*data & 0x80)	/* would be a negative number */
		put_byte(d, 0);
	put_header(d, 0x02, end);
}

static void write_der(const struct der *d, const char *path)
{
	size_t len = sizeof(d->buf) - d->pos;
	FILE *f = fopen(path, "wb");

	if (!f || fwrite(d->buf + d->pos, 1, len, f) != len || fclose(f))
		err(1, "%s", path);
}

static void write_signature(const uint8_t *sig, const char *path)
{
	struct der d = { .pos = sizeof(d.buf) };

	/* SEQUENCE { r, s } */
	put_integer(&d, sig + SIGNATURE_SIZE / 2, SIGNATURE_SIZE / 2);
	put_integer(&d, sig, SIGNATURE_SIZE / 2);
	put_header(&d, 0x30, sizeof(d.buf));
	write_der(&d, path);
}

static void write_pubkey(uint32_t alg, const uint8_t *pub, const char *path)
{
	/* OBJECT IDENTIFIERs with header */
	static const uint8_t oid_dsa[] = {	/* 1.2.840.10040.4.1 */
		0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x38, 0x04, 0x01 };
	static const uint8_t oid_ec[] = {	/* 1.2.840.10045.2.1 */
		0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01 };
	static const uint8_t oid_p256[] = {	/* 1.2.840.10045.3.1.7 */
		0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07 };
	struct der d = { .pos = sizeof(d.buf) };
	size_t end;

	/* SubjectPublicKeyInfo: SEQUENCE { algorithm, BIT STRING key } */
	if (alg == ALG_DSA) {
		put_integer(&d, pub, DSA_PUBKEY_SIZE);
	} else {
		put(&d, pub, ECDSA_PUBKEY_SIZE);
		put_byte(&d, 0x04);	/* uncompressed point */
	}
	put_byte(&d, 0);		/* unused bits */
	put_header(&d, 0x03, sizeof(d.buf));

	end = d.pos;
	if (alg == ALG_DSA) {
		put_integer(&d, dsa_g, sizeof(dsa_g));
		put_integer(&d, dsa_q, sizeof(dsa_q));
		put_integer(&d, dsa_p, sizeof(dsa_p));
		put_header(&d, 0x30, end);
		put(&d, oid_dsa, sizeof(oid_dsa));
	} else {
		put(&d, oid_p256, sizeof(oid_p256));
		put(&d, oid_ec, sizeof(oid_ec));
	}
	put_header(&d, 0x30, end);
	put_header(&d, 0x30, sizeof(d.buf));
	write_der(&d, path);
}

static void parse_digest(const char *hex, uint8_t *digest)
{
	size_t n;

	if (strlen(hex) != 2 * DIGEST_SIZE ||
	    strspn(hex, "0123456789abcdefABCDEF") != 2 * DIGEST_SIZE)
		errx(2, "the hash must have %d hex digits", 2 * DIGEST_SIZE);
	for (n = 0; n < DIGEST_SIZE; n++)
		sscanf(hex + 2 * n, "%2hhx", &digest[n]);
}

int main(int argc, char *argv[])
{
	TEEC_Operation op = { 0 };
	uint8_t digest[DIGEST_SIZE];
	uint8_t out[DSA_PUBKEY_SIZE];
	uint32_t alg;

	if (argc < 3)
		usage();
	if (!strcmp(argv[1], "dsa"))
		alg = ALG_DSA;
	else if (!strcmp(argv[1], "ecdsa"))
		alg = ALG_ECDSA;
	else
		usage();
	op.params[0].value.a = alg;

	if (!strcmp(argv[2], "keygen") && argc == 3) {
		op.paramTypes = TEEC_PARAM_TYPES(TEEC_VALUE_INPUT, TEEC_NONE,
						 TEEC_NONE, TEEC_NONE);
		invoke(CMD_GENERATE_KEY, &op);
	} else if (!strcmp(argv[2], "pubkey") && argc == 4) {
		op.paramTypes = TEEC_PARAM_TYPES(TEEC_VALUE_INPUT,
						 TEEC_MEMREF_TEMP_OUTPUT,
						 TEEC_NONE, TEEC_NONE);
		op.params[1].tmpref.buffer = out;
		op.params[1].tmpref.size = sizeof(out);
		invoke(CMD_GET_PUBLIC_KEY, &op);
		write_pubkey(alg, out, argv[3]);
	} else if (!strcmp(argv[2], "sign") && argc == 5) {
		parse_digest(argv[3], digest);
		op.paramTypes = TEEC_PARAM_TYPES(TEEC_VALUE_INPUT,
						 TEEC_MEMREF_TEMP_INPUT,
						 TEEC_MEMREF_TEMP_OUTPUT,
						 TEEC_NONE);
		op.params[1].tmpref.buffer = digest;
		op.params[1].tmpref.size = sizeof(digest);
		op.params[2].tmpref.buffer = out;
		op.params[2].tmpref.size = SIGNATURE_SIZE;
		invoke(CMD_SIGN_DIGEST, &op);
		write_signature(out, argv[4]);
	} else {
		usage();
	}
	return 0;
}
