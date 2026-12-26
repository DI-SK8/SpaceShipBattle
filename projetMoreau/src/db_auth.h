#ifndef DB_AUTH_H
#define DB_AUTH_H

#include <sqlite3.h>
#include <stddef.h>

typedef enum {
    AUTH_OK_LOGIN = 0,
    AUTH_OK_CREATED = 1,
    AUTH_ERR_INVALID_CREDENTIALS = 2,
    AUTH_ERR_BAD_INPUT = 3,
    AUTH_ERR_DB = 4
} auth_status_t;


auth_status_t db_auth_login_or_register(
    sqlite3 *db,
    const char *username,
    const char *password,
    int *out_user_id
);

#endif /* DB_AUTH_H */