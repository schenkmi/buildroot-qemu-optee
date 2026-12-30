/* Interface between the Linux program and the trusted application. */
#ifndef DSA_SIGN_TA_H
#define DSA_SIGN_TA_H

/* d0f9dd8e-58ed-41d2-87f3-68a8b96e5f09 */
#define DSA_SIGN_TA_UUID \
	{ 0xd0f9dd8e, 0x58ed, 0x41d2, \
	  { 0x87, 0xf3, 0x68, 0xa8, 0xb9, 0x6e, 0x5f, 0x09 } }

/* Algorithms, always in params[0].value.a */
#define ALG_DSA		0	/* DSA, 2048-bit p, 256-bit q */
#define ALG_ECDSA	1	/* ECDSA, NIST P-256 */

#define DIGEST_SIZE	32	/* SHA-256 */
#define SIGNATURE_SIZE	64	/* r || s, 32 bytes each, big endian */
#define DSA_PUBKEY_SIZE		256	/* y */
#define ECDSA_PUBKEY_SIZE	64	/* X || Y */

/*
 * Create a key pair in secure storage. Fails with TEEC_ERROR_ACCESS_CONFLICT
 * if there is one already.
 * params[0] value in: algorithm
 */
#define CMD_GENERATE_KEY	0

/*
 * Read the public key.
 * params[0] value in: algorithm
 * params[1] memref out: public key, big endian
 */
#define CMD_GET_PUBLIC_KEY	1

/*
 * Sign a hash that was calculated outside of the TA.
 * params[0] value in: algorithm
 * params[1] memref in: digest, DIGEST_SIZE bytes
 * params[2] memref out: signature, SIGNATURE_SIZE bytes
 */
#define CMD_SIGN_DIGEST		2

#endif
