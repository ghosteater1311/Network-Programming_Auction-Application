#ifndef ACCOUNT_H
#define ACCOUNT_H

#include <stdint.h>

#define ACCOUNT_USERNAME_MIN 3
#define ACCOUNT_USERNAME_MAX 32

#define ACCOUNT_PASSWORD_MIN 8
#define ACCOUNT_PASSWORD_MAX 128

#define ACCOUNT_SALT_SIZE 16
#define ACCOUNT_HASH_SIZE 32

typedef enum {
    ACCOUNT_OK = 200,
    ACCOUNT_BAD_REQUEST = 400,
    ACCOUNT_UNAUTHORIZED = 401,
    ACCOUNT_NOT_FOUND = 404,
    ACCOUNT_CONFLICT = 409,
    ACCOUNT_ERROR = 500
} AccountResult;

typedef struct {
    int64_t id;
    char username[ACCOUNT_USERNAME_MAX + 1];
    int64_t created_at;
} User;

/* Register a new account. */
int account_register(
    const char *username,
    const char *password,
    int64_t *user_id
);

/* Authenticate a user. */
int account_authenticate(
    const char *username,
    const char *password,
    User *user
);

/* Change the user's password. */
int account_change_password(
    int64_t user_id,
    const char *old_password,
    const char *new_password
);

/* Retrieve user profile. */
int account_get_profile(
    int64_t user_id,
    User *user
);

#endif