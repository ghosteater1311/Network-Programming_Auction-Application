#include "account.h"
#include "db.h"

#include <stdio.h>
#include <string.h>

#include <openssl/rand.h>
#include <openssl/evp.h>
#include <openssl/crypto.h>

/* Validate username. */
static int valid_username(const char *username)
{
    if (username == NULL)
        return 0;

    size_t len = strlen(username);

    if (len < ACCOUNT_USERNAME_MIN ||
        len > ACCOUNT_USERNAME_MAX)
        return 0;

    for (size_t i = 0; i < len; i++) {
        char c = username[i];

        if (!((c >= 'a' && c <= 'z') ||
              (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') ||
              c == '_')) {
            return 0;
        }
    }

    return 1;
}

/* Validate password length. */
static int valid_password(const char *password)
{
    if (password == NULL)
        return 0;

    size_t len = strlen(password);

    return len >= ACCOUNT_PASSWORD_MIN &&
           len <= ACCOUNT_PASSWORD_MAX;
}

/* Convert binary data to hexadecimal text. */
static void to_hex(
    const unsigned char *data,
    size_t len,
    char *output
)
{
    const char hex[] = "0123456789abcdef";

    for (size_t i = 0; i < len; i++) {
        output[i * 2] = hex[data[i] >> 4];
        output[i * 2 + 1] = hex[data[i] & 15];
    }

    output[len * 2] = '\0';
}

/* Generate a random salt. */
static int generate_salt(char *salt)
{
    unsigned char raw[ACCOUNT_SALT_SIZE];

    if (RAND_bytes(raw, sizeof(raw)) != 1)
        return 0;

    to_hex(raw, sizeof(raw), salt);

    return 1;
}

/* Calculate SHA-256(salt + password). */
static int hash_password(
    const char *password,
    const char *salt,
    char *output
)
{
    unsigned char hash[ACCOUNT_HASH_SIZE];
    unsigned int hash_len = 0;

    EVP_MD_CTX *ctx = EVP_MD_CTX_new();

    if (ctx == NULL)
        return 0;

    int ok =
        EVP_DigestInit_ex(ctx, EVP_sha256(), NULL) == 1 &&
        EVP_DigestUpdate(ctx, salt, strlen(salt)) == 1 &&
        EVP_DigestUpdate(ctx, password, strlen(password)) == 1 &&
        EVP_DigestFinal_ex(ctx, hash, &hash_len) == 1;

    EVP_MD_CTX_free(ctx);

    if (!ok || hash_len != ACCOUNT_HASH_SIZE)
        return 0;

    to_hex(hash, hash_len, output);

    return 1;
}
int account_register(
    const char *username,
    const char *password,
    int64_t *user_id
)
{
    if (!valid_username(username) ||
        !valid_password(password) ||
        user_id == NULL) {
        return ACCOUNT_BAD_REQUEST;
    }

    *user_id = 0;

    sqlite3 *db = db_get();

    if (db == NULL)
        return ACCOUNT_ERROR;

    char salt[ACCOUNT_SALT_SIZE * 2 + 1];
    char hash[ACCOUNT_HASH_SIZE * 2 + 1];

    if (!generate_salt(salt))
        return ACCOUNT_ERROR;

    if (!hash_password(password, salt, hash))
        return ACCOUNT_ERROR;

    const char *sql =
        "INSERT INTO users "
        "(username, pass_hash, salt) "
        "VALUES (?, ?, ?);";

    sqlite3_stmt *stmt = NULL;

    if (sqlite3_prepare_v2(
            db, sql, -1, &stmt, NULL
        ) != SQLITE_OK) {
        return ACCOUNT_ERROR;
    }

    if (sqlite3_bind_text(stmt, 1, username, -1,
                          SQLITE_TRANSIENT) != SQLITE_OK ||
        sqlite3_bind_text(stmt, 2, hash, -1,
                          SQLITE_TRANSIENT) != SQLITE_OK ||
        sqlite3_bind_text(stmt, 3, salt, -1,
                          SQLITE_TRANSIENT) != SQLITE_OK) {
        sqlite3_finalize(stmt);
        return ACCOUNT_ERROR;
    }

    int rc = sqlite3_step(stmt);
    int error = sqlite3_extended_errcode(db);

    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE) {
        if (error == SQLITE_CONSTRAINT_UNIQUE)
            return ACCOUNT_CONFLICT;

        return ACCOUNT_ERROR;
    }

    *user_id = sqlite3_last_insert_rowid(db);

    return ACCOUNT_OK;
}
int account_authenticate(
    const char *username,
    const char *password,
    User *user
)
{
    if (!valid_username(username) ||
        !valid_password(password) ||
        user == NULL) {
        return ACCOUNT_BAD_REQUEST;
    }

    memset(user, 0, sizeof(*user));

    sqlite3 *db = db_get();

    if (db == NULL)
        return ACCOUNT_ERROR;

    const char *sql =
        "SELECT id, username, pass_hash, salt, created_at "
        "FROM users WHERE username = ?;";

    sqlite3_stmt *stmt = NULL;

    if (sqlite3_prepare_v2(
            db, sql, -1, &stmt, NULL
        ) != SQLITE_OK) {
        return ACCOUNT_ERROR;
    }

    if (sqlite3_bind_text(
            stmt, 1, username, -1, SQLITE_TRANSIENT
        ) != SQLITE_OK) {
        sqlite3_finalize(stmt);
        return ACCOUNT_ERROR;
    }

    int rc = sqlite3_step(stmt);

    if (rc != SQLITE_ROW) {
        sqlite3_finalize(stmt);

        return rc == SQLITE_DONE
            ? ACCOUNT_UNAUTHORIZED
            : ACCOUNT_ERROR;
    }

    const char *stored_hash =
        (const char *)sqlite3_column_text(stmt, 2);

    const char *salt =
        (const char *)sqlite3_column_text(stmt, 3);

    char calculated_hash[ACCOUNT_HASH_SIZE * 2 + 1];

    if (stored_hash == NULL || salt == NULL ||
        strlen(stored_hash) != ACCOUNT_HASH_SIZE * 2 ||
        strlen(salt) != ACCOUNT_SALT_SIZE * 2 ||
        !hash_password(password, salt, calculated_hash)) {

        sqlite3_finalize(stmt);
        return ACCOUNT_ERROR;
    }

    if (CRYPTO_memcmp(
            stored_hash,
            calculated_hash,
            ACCOUNT_HASH_SIZE * 2
        ) != 0) {

        sqlite3_finalize(stmt);
        return ACCOUNT_UNAUTHORIZED;
    }

    user->id = sqlite3_column_int64(stmt, 0);

    snprintf(
        user->username,
        sizeof(user->username),
        "%s",
        username
    );

    user->created_at = sqlite3_column_int64(stmt, 4);

    sqlite3_finalize(stmt);

    return ACCOUNT_OK;
}

int account_get_profile(
    int64_t user_id,
    User *user
)
{
    if (user_id <= 0 || user == NULL)
        return ACCOUNT_BAD_REQUEST;

    memset(user, 0, sizeof(*user));

    sqlite3 *db = db_get();

    if (db == NULL)
        return ACCOUNT_ERROR;

    const char *sql =
        "SELECT id, username, created_at "
        "FROM users WHERE id = ?;";

    sqlite3_stmt *stmt = NULL;

    if (sqlite3_prepare_v2(
            db, sql, -1, &stmt, NULL
        ) != SQLITE_OK) {
        return ACCOUNT_ERROR;
    }

    if (sqlite3_bind_int64(stmt, 1, user_id)
        != SQLITE_OK) {

        sqlite3_finalize(stmt);
        return ACCOUNT_ERROR;
    }

    int rc = sqlite3_step(stmt);

    if (rc != SQLITE_ROW) {
        sqlite3_finalize(stmt);

        return rc == SQLITE_DONE
            ? ACCOUNT_NOT_FOUND
            : ACCOUNT_ERROR;
    }

    const char *username =
        (const char *)sqlite3_column_text(stmt, 1);

    if (username == NULL) {
        sqlite3_finalize(stmt);
        return ACCOUNT_ERROR;
    }

    user->id = sqlite3_column_int64(stmt, 0);

    snprintf(
        user->username,
        sizeof(user->username),
        "%s",
        username
    );

    user->created_at = sqlite3_column_int64(stmt, 2);

    sqlite3_finalize(stmt);

    return ACCOUNT_OK;
}
int account_change_password(
    int64_t user_id,
    const char *old_password,
    const char *new_password
)
{
    if (user_id <= 0 ||
        !valid_password(old_password) ||
        !valid_password(new_password)) {
        return ACCOUNT_BAD_REQUEST;
    }

    User user;

    int result = account_get_profile(user_id, &user);

    if (result != ACCOUNT_OK)
        return result;

    User authenticated_user;

    result = account_authenticate(
        user.username,
        old_password,
        &authenticated_user
    );

    if (result != ACCOUNT_OK)
        return result;

    char salt[ACCOUNT_SALT_SIZE * 2 + 1];
    char hash[ACCOUNT_HASH_SIZE * 2 + 1];

    if (!generate_salt(salt))
        return ACCOUNT_ERROR;

    if (!hash_password(new_password, salt, hash))
        return ACCOUNT_ERROR;

    sqlite3 *db = db_get();

    if (db == NULL)
        return ACCOUNT_ERROR;

    const char *sql =
        "UPDATE users "
        "SET pass_hash = ?, salt = ? "
        "WHERE id = ?;";

    sqlite3_stmt *stmt = NULL;

    if (sqlite3_prepare_v2(
            db, sql, -1, &stmt, NULL
        ) != SQLITE_OK) {
        return ACCOUNT_ERROR;
    }

    if (sqlite3_bind_text(
            stmt, 1, hash, -1, SQLITE_TRANSIENT
        ) != SQLITE_OK ||

        sqlite3_bind_text(
            stmt, 2, salt, -1, SQLITE_TRANSIENT
        ) != SQLITE_OK ||

        sqlite3_bind_int64(
            stmt, 3, user_id
        ) != SQLITE_OK) {

        sqlite3_finalize(stmt);
        return ACCOUNT_ERROR;
    }

    int rc = sqlite3_step(stmt);

    sqlite3_finalize(stmt);

    if (rc != SQLITE_DONE)
        return ACCOUNT_ERROR;

    if (sqlite3_changes(db) != 1)
        return ACCOUNT_NOT_FOUND;

    return ACCOUNT_OK;
}