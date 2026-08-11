/* src/auth.h
 * ONVIF WS-UsernameToken authentication interface.
 * Supports both PasswordText and PasswordDigest modes.
 */
#ifndef ONVIF_AUTH_H
#define ONVIF_AUTH_H

#include "stdsoap2.h"
#include "wsse_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Opaque credential store.  Initialise once at startup. */
typedef struct onvif_user_db onvif_user_db_t;

/*
 * auth_db_create() — build a credential table from a null-terminated array
 * of { "username", "password" } pairs.
 *
 * Example:
 *   static const char *creds[] = { "admin", "admin123", NULL };
 *   g_auth_db = auth_db_create(creds);
 */
onvif_user_db_t *auth_db_create(const char *const *user_pass_pairs);
void             auth_db_destroy(onvif_user_db_t *db);

/*
 * check_auth() — verify WS-UsernameToken credentials against the database.
 *
 * Returns:
 *   0  — authentication passed
 *  -1  — no Security header present (no auth attempted)
 *  -2  — username not found
 *  -3  — password mismatch
 *  -4  — nonce/digest verification failed (PasswordDigest)
 */
int check_auth(struct soap *soap, const onvif_user_db_t *db);

/*
 * soap_send_fault_auth() — send a SOAP 1.2 NotAuthenticated fault and
 * return SOAP_FAULT so the caller can propagate the error immediately.
 */
int soap_send_fault_auth(struct soap *soap);

/*
 * soap_in_wsse_security() — low-level gSOAP XML parser for wsse:Security.
 * Called from onvif_gen/soapC.c's soap_in_SOAP_ENV__Header.
 * Allocates all strings via soap_strdup() (soap-managed memory).
 */
struct wsse__Security *soap_in_wsse_security(struct soap *soap,
                                             const char *tag,
                                             struct wsse__Security **pp);

#ifdef __cplusplus
}
#endif

#endif /* ONVIF_AUTH_H */
