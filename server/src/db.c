
#include "db.h"

#include <stdio.h>
#include <stdlib.h>

#define MAX_SCHEMA_SIZE (1024 * 1024)

/* Shared database connection. */
static sqlite3 *g_db = NULL;

/* =============================================
 * Open database connection
 * ============================================= */

int db_open(const char *path)
{
    if (path == NULL || g_db != NULL) {
        return -1;
    }

    int rc = sqlite3_open(path, &g_db);

    if (rc != SQLITE_OK) {
        fprintf(stderr, "[DB] Open failed: %s\n",
                g_db ? sqlite3_errmsg(g_db)
                     : "Unknown error");

        sqlite3_close(g_db);
        g_db = NULL;

        return -1;
    }

    /* Enable foreign key constraints. */
    if (db_exec("PRAGMA foreign_keys = ON;") != 0) {
        db_close();
        return -1;
    }

    /* Wait briefly when the database is locked. */
    if (sqlite3_busy_timeout(g_db, 3000) != SQLITE_OK) {
        db_close();
        return -1;
    }

    printf("[DB] Connected successfully.\n");

    return 0;
}

/* =============================================
 * Close database connection
 * ============================================= */

void db_close(void)
{
    if (g_db == NULL) {
        return;
    }

    int rc = sqlite3_close(g_db);

    if (rc != SQLITE_OK) {
        fprintf(stderr, "[DB] Close failed: %s\n",
                sqlite3_errmsg(g_db));
        return;
    }

    g_db = NULL;

    printf("[DB] Connection closed.\n");
}

/* =============================================
 * Get database connection
 * ============================================= */

sqlite3 *db_get(void)
{
    return g_db;
}

/* =============================================
 * Execute SQL
 * ============================================= */

int db_exec(const char *sql)
{
    if (g_db == NULL || sql == NULL) {
        return -1;
    }

    char *error_message = NULL;

    int rc = sqlite3_exec(
        g_db,
        sql,
        NULL,
        NULL,
        &error_message
    );

    if (rc != SQLITE_OK) {
        fprintf(stderr, "[DB] SQL error: %s\n",
                error_message
                    ? error_message
                    : sqlite3_errmsg(g_db));

        sqlite3_free(error_message);

        return -1;
    }

    return 0;
}

/* =============================================
 * Initialize database schema
 * ============================================= */

int db_init_schema(const char *schema_path)
{
    if (g_db == NULL || schema_path == NULL) {
        return -1;
    }

    FILE *file = fopen(schema_path, "rb");

    if (file == NULL) {
        perror("[DB] Cannot open schema file");
        return -1;
    }

    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return -1;
    }

    long file_size = ftell(file);

    if (file_size <= 0 ||
        file_size > MAX_SCHEMA_SIZE) {

        fprintf(stderr, "[DB] Invalid schema size.\n");

        fclose(file);
        return -1;
    }

    rewind(file);

    char *sql = malloc((size_t)file_size + 1);

    if (sql == NULL) {
        fclose(file);
        return -1;
    }

    size_t bytes_read = fread(
        sql,
        1,
        (size_t)file_size,
        file
    );

    fclose(file);

    if (bytes_read != (size_t)file_size) {
        free(sql);
        return -1;
    }

    sql[bytes_read] = '\0';

    int result = db_exec(sql);

    free(sql);

    if (result != 0) {
        if (!sqlite3_get_autocommit(g_db)) {
            db_rollback();
        }

        return -1;
    }

    printf("[DB] Schema initialized successfully.\n");

    return 0;
}

/* =============================================
 * Transaction management
 * ============================================= */

int db_begin(void)
{
    return db_exec("BEGIN IMMEDIATE TRANSACTION;");
}

int db_commit(void)
{
    return db_exec("COMMIT;");
}

int db_rollback(void)
{
    return db_exec("ROLLBACK;");
}
