
#include "db.h"

#include <assert.h>
#include <stdio.h>

/* Count records in the users table. */

static int count_users(void)
{
    sqlite3_stmt *stmt = NULL;

    int rc = sqlite3_prepare_v2(
        db_get(),
        "SELECT COUNT(*) FROM users;",
        -1,
        &stmt,
        NULL
    );

    assert(rc == SQLITE_OK);
    assert(sqlite3_step(stmt) == SQLITE_ROW);

    int count = sqlite3_column_int(stmt, 0);

    sqlite3_finalize(stmt);

    return count;
}

int main(void)
{
    printf("================================\n");
    printf(" DATABASE MODULE TEST\n");
    printf("================================\n\n");

    /* Test 1: Open database. */

    assert(db_open(":memory:") == 0);
    assert(db_get() != NULL);

    printf("[PASS] Database connection\n");

    /* Test 2: Initialize schema. */

    assert(
        db_init_schema("server/sql/schema.sql") == 0
    );

    printf("[PASS] Schema initialization\n");

    /* Test 3: Insert user. */

    assert(db_exec(
        "INSERT INTO users "
        "(username, pass_hash, salt) "
        "VALUES ('testuser', 'testhash', 'testsalt');"
    ) == 0);

    assert(count_users() == 1);

    printf("[PASS] Insert user\n");

    /* Test 4: Unique username constraint. */

    assert(db_exec(
        "INSERT INTO users "
        "(username, pass_hash, salt) "
        "VALUES ('testuser', 'hash2', 'salt2');"
    ) != 0);

    assert(count_users() == 1);

    printf("[PASS] Unique username constraint\n");

    /* Test 5: Foreign key constraint. */

    assert(db_exec(
        "INSERT INTO rooms (name, owner_id) "
        "VALUES ('Invalid Room', 99999);"
    ) != 0);

    printf("[PASS] Foreign key constraint\n");

    /* Test 6: Transaction rollback. */

    assert(db_begin() == 0);

    assert(db_exec(
        "INSERT INTO users "
        "(username, pass_hash, salt) "
        "VALUES ('rollbackuser', 'hash', 'salt');"
    ) == 0);

    assert(count_users() == 2);

    assert(db_rollback() == 0);

    assert(count_users() == 1);

    printf("[PASS] Transaction rollback\n");

    /* Test 7: Transaction commit. */

    assert(db_begin() == 0);

    assert(db_exec(
        "INSERT INTO users "
        "(username, pass_hash, salt) "
        "VALUES ('commituser', 'hash', 'salt');"
    ) == 0);

    assert(db_commit() == 0);

    assert(count_users() == 2);

    printf("[PASS] Transaction commit\n");

    /* Test 8: Close database. */

    db_close();

    assert(db_get() == NULL);

    printf("[PASS] Close database\n");

    printf("\n================================\n");
    printf(" ALL 8 TESTS PASSED\n");
    printf("================================\n");

    return 0;
}
