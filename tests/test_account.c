#include <stdio.h>
#include <assert.h>
#include <string.h>

#include "db.h"
#include "account.h"

int main(void)
{
    int64_t user_id = 0;
    int64_t temp_id = 0;
    User user;

    printf("=== ACCOUNT MODULE TEST ===\n\n");

    assert(db_open(":memory:") == 0);

    assert(
        db_init_schema("server/sql/schema.sql") == 0
    );

    printf("[PASS] Initialize database\n");

    /* =========================
       REGISTER TESTS
       ========================= */

    assert(account_register(
        "alice", "auction123", &user_id
    ) == ACCOUNT_OK);

    assert(user_id > 0);

    printf("[PASS] 01 Register valid account\n");

    assert(account_register(
        "alice", "another123", &temp_id
    ) == ACCOUNT_CONFLICT);

    printf("[PASS] 02 Reject duplicate username\n");

    assert(account_register(
        "ab", "auction123", &temp_id
    ) == ACCOUNT_BAD_REQUEST);

    printf("[PASS] 03 Reject short username\n");

    assert(account_register(
        "bob", "123", &temp_id
    ) == ACCOUNT_BAD_REQUEST);

    printf("[PASS] 04 Reject short password\n");

    assert(account_register(
        "alice@123", "auction123", &temp_id
    ) == ACCOUNT_BAD_REQUEST);

    printf("[PASS] 05 Reject invalid username\n");

    /* =========================
       LOGIN TESTS
       ========================= */

    assert(account_authenticate(
        "alice", "auction123", &user
    ) == ACCOUNT_OK);

    assert(user.id == user_id);
    assert(strcmp(user.username, "alice") == 0);

    printf("[PASS] 06 Login successfully\n");

    assert(account_authenticate(
        "alice", "wrongpassword", &user
    ) == ACCOUNT_UNAUTHORIZED);

    printf("[PASS] 07 Reject wrong password\n");

    assert(account_authenticate(
        "unknown_user", "auction123", &user
    ) == ACCOUNT_UNAUTHORIZED);

    printf("[PASS] 08 Reject unknown user\n");

    /* =========================
       PROFILE TESTS
       ========================= */

    assert(account_get_profile(
        user_id, &user
    ) == ACCOUNT_OK);

    assert(user.id == user_id);
    assert(strcmp(user.username, "alice") == 0);
    assert(user.created_at > 0);

    printf("[PASS] 09 Get user profile\n");

    assert(account_get_profile(
        999999, &user
    ) == ACCOUNT_NOT_FOUND);

    printf("[PASS] 10 Reject unknown user ID\n");

    /* =========================
       CHANGE PASSWORD TESTS
       ========================= */

    assert(account_change_password(
        user_id,
        "wrongpassword",
        "newpassword123"
    ) == ACCOUNT_UNAUTHORIZED);

    printf("[PASS] 11 Reject wrong old password\n");

    assert(account_change_password(
        user_id,
        "auction123",
        "123"
    ) == ACCOUNT_BAD_REQUEST);

    printf("[PASS] 12 Reject short new password\n");

    assert(account_change_password(
        user_id,
        "auction123",
        "newpassword123"
    ) == ACCOUNT_OK);

    printf("[PASS] 13 Change password successfully\n");

    assert(account_authenticate(
        "alice", "auction123", &user
    ) == ACCOUNT_UNAUTHORIZED);

    printf("[PASS] 14 Reject old password\n");

    assert(account_authenticate(
        "alice", "newpassword123", &user
    ) == ACCOUNT_OK);

    printf("[PASS] 15 Login with new password\n");

    db_close();

    printf("\n============================\n");
    printf("ALL 15 ACCOUNT TESTS PASSED\n");
    printf("============================\n");

    return 0;
}