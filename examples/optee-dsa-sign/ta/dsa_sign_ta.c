/*
 * Signs a hash that was calculated outside of this TA. The private key is
 * created in here, lives in secure storage and never leaves the TA.
 */
#include <string.h>
#include <tee_internal_api.h>
#include <tee_internal_api_extensions.h>

#include <dsa_params.h>
#include <dsa_sign_ta.h>

struct alg {
	const char *key_id;	/* object ID in secure storage */
	uint32_t key_type;
	uint32_t key_bits;
	uint32_t sign_alg;
	uint32_t pub_attr[2];	/* 0: not used */
	uint32_t pub_part_size;
};

static const struct alg algs[] = {
	[ALG_DSA] = {
		.key_id = "dsa-key",
		.key_type = TEE_TYPE_DSA_KEYPAIR,
		.key_bits = 2048,
		.sign_alg = TEE_ALG_DSA_SHA256,
		.pub_attr = { TEE_ATTR_DSA_PUBLIC_VALUE },
		.pub_part_size = DSA_PUBKEY_SIZE,
	},
	[ALG_ECDSA] = {
		.key_id = "ecdsa-key",
		.key_type = TEE_TYPE_ECDSA_KEYPAIR,
		.key_bits = 256,
		.sign_alg = TEE_ALG_ECDSA_SHA256,
		.pub_attr = { TEE_ATTR_ECC_PUBLIC_VALUE_X,
			      TEE_ATTR_ECC_PUBLIC_VALUE_Y },
		.pub_part_size = ECDSA_PUBKEY_SIZE / 2,
	},
};

static TEE_Result open_key(const struct alg *alg, TEE_ObjectHandle *key)
{
	return TEE_OpenPersistentObject(TEE_STORAGE_PRIVATE, alg->key_id,
					strlen(alg->key_id),
					TEE_DATA_FLAG_ACCESS_READ, key);
}

static TEE_Result generate_key(const struct alg *alg)
{
	TEE_ObjectHandle key = TEE_HANDLE_NULL;
	TEE_ObjectHandle stored = TEE_HANDLE_NULL;
	TEE_Attribute attr[3] = { };
	uint32_t count = 0;
	TEE_Result res = TEE_ERROR_GENERIC;

	/* Do not generate a key that cannot be stored afterwards. */
	res = open_key(alg, &stored);
	if (!res) {
		TEE_CloseObject(stored);
		return TEE_ERROR_ACCESS_CONFLICT;
	}
	if (res != TEE_ERROR_ITEM_NOT_FOUND)
		return res;

	if (alg->key_type == TEE_TYPE_DSA_KEYPAIR) {
		TEE_InitRefAttribute(&attr[0], TEE_ATTR_DSA_PRIME,
				     dsa_p, sizeof(dsa_p));
		TEE_InitRefAttribute(&attr[1], TEE_ATTR_DSA_SUBPRIME,
				     dsa_q, sizeof(dsa_q));
		TEE_InitRefAttribute(&attr[2], TEE_ATTR_DSA_BASE,
				     dsa_g, sizeof(dsa_g));
		count = 3;
	} else {
		TEE_InitValueAttribute(&attr[0], TEE_ATTR_ECC_CURVE,
				       TEE_ECC_CURVE_NIST_P256, 0);
		count = 1;
	}

	res = TEE_AllocateTransientObject(alg->key_type, alg->key_bits, &key);
	if (res)
		return res;

	res = TEE_GenerateKey(key, alg->key_bits, attr, count);
	if (res)
		goto out;

	/* For signing only: not even this TA can read the private key back. */
	res = TEE_RestrictObjectUsage1(key, TEE_USAGE_SIGN);
	if (res)
		goto out;

	/* Without TEE_DATA_FLAG_OVERWRITE an existing key is never replaced. */
	res = TEE_CreatePersistentObject(TEE_STORAGE_PRIVATE, alg->key_id,
					 strlen(alg->key_id),
					 TEE_DATA_FLAG_ACCESS_READ, key,
					 NULL, 0, &stored);
	if (!res)
		TEE_CloseObject(stored);
out:
	TEE_FreeTransientObject(key);
	return res;
}

static TEE_Result get_public_key(const struct alg *alg, void *buf, size_t *size)
{
	TEE_ObjectHandle key = TEE_HANDLE_NULL;
	uint8_t pub[DSA_PUBKEY_SIZE] = { };
	uint8_t part[DSA_PUBKEY_SIZE] = { };
	size_t part_size = alg->pub_part_size;
	size_t needed = 0;
	size_t n = 0;
	TEE_Result res = TEE_ERROR_GENERIC;

	res = open_key(alg, &key);
	if (res)
		return res;

	for (n = 0; n < 2 && alg->pub_attr[n]; n++) {
		size_t len = part_size;

		res = TEE_GetObjectBufferAttribute(key, alg->pub_attr[n],
						   part, &len);
		if (res)
			goto out;
		/* Leading zero bytes are not returned: align to the right. */
		TEE_MemMove(pub + needed + part_size - len, part, len);
		needed += part_size;
	}

	if (*size < needed)
		res = TEE_ERROR_SHORT_BUFFER;
	else
		TEE_MemMove(buf, pub, needed);
	*size = needed;
out:
	TEE_CloseObject(key);
	return res;
}

static TEE_Result sign_digest(const struct alg *alg, const void *digest,
			      size_t digest_size, void *sig, size_t *sig_size)
{
	TEE_OperationHandle op = TEE_HANDLE_NULL;
	TEE_ObjectHandle key = TEE_HANDLE_NULL;
	uint8_t local_digest[DIGEST_SIZE] = { };
	TEE_Result res = TEE_ERROR_GENERIC;

	/* A wrong size would make TEE_AsymmetricSignDigest() panic the TA. */
	if (digest_size != DIGEST_SIZE)
		return TEE_ERROR_BAD_PARAMETERS;
	if (*sig_size < SIGNATURE_SIZE) {
		*sig_size = SIGNATURE_SIZE;
		return TEE_ERROR_SHORT_BUFFER;
	}

	/* The buffer is shared with Linux, which could change it meanwhile. */
	TEE_MemMove(local_digest, digest, sizeof(local_digest));

	res = open_key(alg, &key);
	if (res)
		return res;

	res = TEE_AllocateOperation(&op, alg->sign_alg, TEE_MODE_SIGN,
				    alg->key_bits);
	if (res)
		goto out;

	res = TEE_SetOperationKey(op, key);
	if (res)
		goto out;

	/* Takes the finished hash. Nothing is hashed again in here. */
	res = TEE_AsymmetricSignDigest(op, NULL, 0, local_digest,
				       sizeof(local_digest), sig, sig_size);
out:
	if (op != TEE_HANDLE_NULL)
		TEE_FreeOperation(op);
	TEE_CloseObject(key);
	return res;
}

TEE_Result TA_InvokeCommandEntryPoint(void *session __unused, uint32_t cmd,
				      uint32_t types, TEE_Param params[4])
{
	const struct alg *alg = NULL;

	if (TEE_PARAM_TYPE_GET(types, 0) != TEE_PARAM_TYPE_VALUE_INPUT ||
	    params[0].value.a >= sizeof(algs) / sizeof(algs[0]))
		return TEE_ERROR_BAD_PARAMETERS;
	alg = &algs[params[0].value.a];

	switch (cmd) {
	case CMD_GENERATE_KEY:
		if (types != TEE_PARAM_TYPES(TEE_PARAM_TYPE_VALUE_INPUT,
					     TEE_PARAM_TYPE_NONE,
					     TEE_PARAM_TYPE_NONE,
					     TEE_PARAM_TYPE_NONE))
			return TEE_ERROR_BAD_PARAMETERS;
		return generate_key(alg);
	case CMD_GET_PUBLIC_KEY:
		if (types != TEE_PARAM_TYPES(TEE_PARAM_TYPE_VALUE_INPUT,
					     TEE_PARAM_TYPE_MEMREF_OUTPUT,
					     TEE_PARAM_TYPE_NONE,
					     TEE_PARAM_TYPE_NONE))
			return TEE_ERROR_BAD_PARAMETERS;
		return get_public_key(alg, params[1].memref.buffer,
				      &params[1].memref.size);
	case CMD_SIGN_DIGEST:
		if (types != TEE_PARAM_TYPES(TEE_PARAM_TYPE_VALUE_INPUT,
					     TEE_PARAM_TYPE_MEMREF_INPUT,
					     TEE_PARAM_TYPE_MEMREF_OUTPUT,
					     TEE_PARAM_TYPE_NONE))
			return TEE_ERROR_BAD_PARAMETERS;
		return sign_digest(alg, params[1].memref.buffer,
				   params[1].memref.size,
				   params[2].memref.buffer,
				   &params[2].memref.size);
	default:
		return TEE_ERROR_NOT_SUPPORTED;
	}
}

TEE_Result TA_CreateEntryPoint(void)
{
	return TEE_SUCCESS;
}

void TA_DestroyEntryPoint(void)
{
}

TEE_Result TA_OpenSessionEntryPoint(uint32_t types __unused,
				    TEE_Param params[4] __unused,
				    void **session __unused)
{
	return TEE_SUCCESS;
}

void TA_CloseSessionEntryPoint(void *session __unused)
{
}
