#ifndef DB_HOF_H
#define DB_HOF_H

#include <sqlite3.h>

#define HOF_MAX_ENTRIES 20
#define HOF_USERNAME_MAX 64

typedef struct {
    int rank;
    int user_id;
    char username[HOF_USERNAME_MAX];
    int kills;
    int deaths;
    int best_score;
} hof_entry_t;

int db_hof_record_match(sqlite3 *db, int user_id, int won, int score);
int db_hof_top(sqlite3 *db, int limit, hof_entry_t *out, int max_out, int *out_count);

#endif