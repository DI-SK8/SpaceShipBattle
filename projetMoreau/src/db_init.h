#ifndef DB_INIT_H
#define DB_INIT_H

#include <sqlite3.h>


int db_init_verify_schema(sqlite3 *db, const char *schema_path_hint);

#endif