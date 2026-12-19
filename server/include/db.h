
#ifndef DB_H
#define DB_H

#include <sqlite3.h>

/* Open a database connection. */
int db_open(const char *path);

/* Close the database connection. */
void db_close(void);

/* Return the current database connection. */
sqlite3 *db_get(void);

/* Execute an SQL statement. */
int db_exec(const char *sql);

/* Initialize the database from an SQL file. */
int db_init_schema(const char *schema_path);

/* Begin a database transaction. */
int db_begin(void);

/* Commit a database transaction. */
int db_commit(void);

/* Roll back a database transaction. */
int db_rollback(void);

#endif
