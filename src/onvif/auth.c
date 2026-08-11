/* src/auth.c
 * ONVIF WS-UsernameToken authentication.
 *
 * Supports:
 *   PasswordText   — plaintext password comparison
 *   PasswordDigest — Base64(SHA1(nonce + created + password)) comparison
 *
 * All string allocations inside soap_in_wsse_security() use soap_strdup()
 * so memory is managed by the gSOAP request pool and freed automatically
 * at the end of each request.
 */

#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#include <openssl/sha.h>

#include "stdsoap2.h"
#include "soapH.h"
#include "auth.h"

/* =========================================================================
 * Credential store
 * ========================================================================= */

struct onvif_user_entry {
    char *username;
    char *password;
};

struct onvif_user_db {
    struct onvif_user_entry *entries;
    int count;
};

onvif_user_db_t *auth_db_create(const char *const *pairs)
{
    onvif_user_db_t *db = (onvif_user_db_t *)malloc(sizeof(*db));
    if (!db) return NULL;
    db->count = 0;
    db->entries = NULL;

    if (!pairs) return db;

    /* Count pairs (each pair = two consecutive non-NULL pointers) */
    int n = 0;
    while (pairs[n * 2]) n++;

    db->entries = (struct onvif_user_entry *)malloc(n * sizeof(*db->entries));
    if (!db->entries) { free(db); return NULL; }

    for (int i = 0; i < n; i++) {
        db->entries[i].username = strdup(pairs[i * 2]);
        db->entries[i].password = strdup(pairs[i * 2 + 1]);
    }
    db->count = n;
    return db;
}

void auth_db_destroy(onvif_user_db_t *db)
{
    if (!db) return;
    for (int i = 0; i < db->count; i++) {
        free(db->entries[i].username);
        free(db->entries[i].password);
    }
    free(db->entries);
    free(db);
}

static const char *auth_db_lookup(const onvif_user_db_t *db, const char *username)
{
    for (int i = 0; i < db->count; i++)
        if (strcmp(db->entries[i].username, username) == 0)
            return db->entries[i].password;
    return NULL;
}

/* =========================================================================
 * PasswordDigest verification
 * =========================================================================
 * digest = Base64( SHA1( Base64Decode(nonce) + created + password ) )
 * ========================================================================= */

static int verify_digest(struct soap *soap,
                         const char *nonce_b64,
                         const char *created,
                         const char *password,
                         const char *given_b64)
{
    int nonce_len = 0;
    const char *nonce_raw = soap_base642s(soap, nonce_b64, NULL, 0, &nonce_len);
    if (!nonce_raw || nonce_len <= 0) return -1;

    size_t created_len = created ? strlen(created) : 0;
    size_t pass_len    = strlen(password);
    size_t total       = (size_t)nonce_len + created_len + pass_len;

    unsigned char *buf = (unsigned char *)malloc(total);
    if (!buf) return -1;

    memcpy(buf, nonce_raw, (size_t)nonce_len);
    if (created_len)
        memcpy(buf + nonce_len, created, created_len);
    memcpy(buf + nonce_len + created_len, password, pass_len);

    unsigned char sha1[SHA_DIGEST_LENGTH]; /* 20 bytes */
    SHA1(buf, total, sha1);
    free(buf);

    const char *computed = soap_s2base64(soap, sha1, NULL, SHA_DIGEST_LENGTH);
    if (!computed) return -1;

    return strcmp(computed, given_b64) == 0 ? 0 : -1;
}

/* =========================================================================
 * check_auth()
 * ========================================================================= */

int check_auth(struct soap *soap, const onvif_user_db_t *db)
{
    if (!soap->header || !soap->header->wsse__Security)
        return -1; /* no Security header */

    struct wsse__UsernameToken *tok =
        soap->header->wsse__Security->UsernameToken;
    if (!tok || !tok->Username || !tok->Password || !tok->Password->__item)
        return -1;

    const char *stored = auth_db_lookup(db, tok->Username);
    if (!stored)
        return -2; /* unknown user */

    const char *ptype = tok->Password->Type;
    const char *pval  = tok->Password->__item;

    /* PasswordText: direct comparison */
    if (!ptype || strstr(ptype, "PasswordText")) {
        return strcmp(pval, stored) == 0 ? 0 : -3;
    }

    /* PasswordDigest: SHA1-based verification */
    if (strstr(ptype, "PasswordDigest")) {
        if (!tok->Nonce)
            return -4;
        int rc = verify_digest(soap,
                               tok->Nonce,
                               tok->wsu__Created,
                               stored,
                               pval);
        return rc == 0 ? 0 : -3;
    }

    return -3; /* unknown password type */
}

/* =========================================================================
 * soap_send_fault_auth() — SOAP fault for unauthorized
 * ========================================================================= */

int soap_send_fault_auth(struct soap *soap)
{
    soap->error = 401;
    return soap_sender_fault(soap,
        "NotAuthorized",
        "The server requires valid ONVIF credentials (WS-UsernameToken).");
}

/* =========================================================================
 * soap_in_wsse_security()
 *
 * Low-level gSOAP XML parser for:
 *   <wsse:Security>
 *     <wsse:UsernameToken>
 *       <wsse:Username>...</wsse:Username>
 *       <wsse:Password Type="...">...</wsse:Password>
 *       <wsse:Nonce>...</wsse:Nonce>
 *       <wsu:Created>...</wsu:Created>
 *     </wsse:UsernameToken>
 *   </wsse:Security>
 *
 * Called from onvif_gen/soapC.c :: soap_in_SOAP_ENV__Header().
 * Returns a pointer to the allocated struct on success, NULL on failure.
 * All memory is soap-managed (freed automatically after each request).
 * ========================================================================= */

struct wsse__Security *soap_in_wsse_security(struct soap *soap,
                                             const char *tag,
                                             struct wsse__Security **pp)
{
    /* Enter <wsse:Security> */
    if (soap_element_begin_in(soap, tag, 0, NULL))
        return NULL;

    struct wsse__Security *sec =
        (struct wsse__Security *)soap_malloc(soap, sizeof(*sec));
    if (!sec) return NULL;
    memset(sec, 0, sizeof(*sec));

    if (pp) *pp = sec;

    /* Parse child elements */
    for (;;) {
        soap->error = SOAP_TAG_MISMATCH;

        /* <wsse:UsernameToken> */
        if (soap->error == SOAP_TAG_MISMATCH &&
            !soap_element_begin_in(soap, "wsse:UsernameToken", 0, NULL))
        {
            struct wsse__UsernameToken *tok =
                (struct wsse__UsernameToken *)soap_malloc(soap, sizeof(*tok));
            if (!tok) return NULL;
            memset(tok, 0, sizeof(*tok));
            sec->UsernameToken = tok;

            /* Parse UsernameToken children */
            for (;;) {
                soap->error = SOAP_TAG_MISMATCH;

                /* <wsse:Username> */
                if (soap->error == SOAP_TAG_MISMATCH &&
                    !soap_element_begin_in(soap, "wsse:Username", 0, NULL))
                {
                    const char *v = soap_value(soap);
                    tok->Username = v ? soap_strdup(soap, v) : NULL;
                    if (soap_element_end_in(soap, "wsse:Username")) return NULL;
                    soap->error = SOAP_OK;
                    continue;
                }

                /* <wsse:Password> */
                if (soap->error == SOAP_TAG_MISMATCH &&
                    !soap_element_begin_in(soap, "wsse:Password", 0, NULL))
                {
                    struct wsse__Password *pw =
                        (struct wsse__Password *)soap_malloc(soap, sizeof(*pw));
                    if (!pw) return NULL;
                    memset(pw, 0, sizeof(*pw));
                    tok->Password = pw;

                    /* Read Type attribute (available right after begin_in) */
                    const char *type_attr =
                        soap_attr_value(soap, "Type", 0, 0);
                    pw->Type = type_attr ? soap_strdup(soap, type_attr) : NULL;

                    const char *v = soap_value(soap);
                    pw->__item = v ? soap_strdup(soap, v) : NULL;
                    if (soap_element_end_in(soap, "wsse:Password")) return NULL;
                    soap->error = SOAP_OK;
                    continue;
                }

                /* <wsse:Nonce> */
                if (soap->error == SOAP_TAG_MISMATCH &&
                    !soap_element_begin_in(soap, "wsse:Nonce", 0, NULL))
                {
                    const char *v = soap_value(soap);
                    tok->Nonce = v ? soap_strdup(soap, v) : NULL;
                    if (soap_element_end_in(soap, "wsse:Nonce")) return NULL;
                    soap->error = SOAP_OK;
                    continue;
                }

                /* <wsu:Created> */
                if (soap->error == SOAP_TAG_MISMATCH &&
                    !soap_element_begin_in(soap, "wsu:Created", 0, NULL))
                {
                    const char *v = soap_value(soap);
                    tok->wsu__Created = v ? soap_strdup(soap, v) : NULL;
                    if (soap_element_end_in(soap, "wsu:Created")) return NULL;
                    soap->error = SOAP_OK;
                    continue;
                }

                if (soap->error == SOAP_TAG_MISMATCH)
                    soap->error = soap_ignore_element(soap);
                if (soap->error == SOAP_NO_TAG) break;
                if (soap->error) return NULL;
            }

            if (soap_element_end_in(soap, "wsse:UsernameToken")) return NULL;
            soap->error = SOAP_OK;
            continue;
        }

        if (soap->error == SOAP_TAG_MISMATCH)
            soap->error = soap_ignore_element(soap);
        if (soap->error == SOAP_NO_TAG) break;
        if (soap->error) return NULL;
    }

    if (soap_element_end_in(soap, tag)) return NULL;
    return sec;
}
