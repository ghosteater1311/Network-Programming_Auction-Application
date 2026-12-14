#include "../../common/common.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

static const struct {
    const char *name, *arguments;
} commands[] = {
    {CMD_REGISTER, "username=... password=..."}, {CMD_LOGIN, "username=... password=..."},
    {CMD_CHANGE_PASS, "old_password=... new_password=..."}, {CMD_LOGOUT, ""}, {CMD_PING, ""},
    {CMD_ROOM_LIST, ""}, {CMD_ROOM_INFO, "room_id=..."},
    {CMD_ROOM_CREATE, "name=... [description=...] [password=...]"},
    {CMD_ROOM_JOIN, "room_id=... [password=...]"}, {CMD_ROOM_LEAVE, ""},
    {CMD_ROOM_KICK, "target_user_id=..."},
    {CMD_ITEM_CREATE, "name=... start_price=... buy_now_price=... duration_sec=... [scheduled_start=...] [description=...]"},
    {CMD_ITEM_DELETE, "item_id=..."}, {CMD_ITEM_LIST, "[room_id=...] [status=all|past|current|upcoming]"},
    {CMD_ITEM_SEARCH, "[q=...] [from=...] [to=...] [status=all|PENDING|ACTIVE|SOLD|UNSOLD]"},
    {CMD_BID, "item_id=... amount=..."}, {CMD_BUY_NOW, "item_id=..."},
    {CMD_HISTORY, "[filter=all|bid|won|sold]"}, {CMD_STATS, ""}
};

static char *skip_space(char *s)
{
    while(*s == ' ' || *s == '\t') ++s;
    return s;
}

static void help(void)
{
    puts("Enter one command per line. Put values with spaces in double quotes.");
    puts("Example: ITEM_SEARCH q=\"film camera\"");
    for(size_t i = 0; i < sizeof(commands)/sizeof(commands[0]); ++i)
        printf("  %-12s %s\n", commands[i].name, commands[i].arguments);
    puts("  time         Show time left for the current item\n  quit         Close the client");
    puts("Times are epoch seconds, money is VND. A ROOM_CREATE password makes the room private;");
    puts("ROOM_CREATE joins you as seller. Only the room owner can create items.");
    puts("After the seller leaves, bids still count. The room closes after 2 minutes unless the seller rejoins.");
    puts("ITEM_CREATE scheduled_start defaults to 0 (start now).");
}

/* Decode a single terminal value in place; leave the cursor at the next key. */
static char *read_value(char *p, char **next)
{
    int quoted = *p == '"';
    if(quoted) ++p;
    char *value = p, *out = p;
    while(*p) 
    {
        if(quoted ? *p == '"' : (*p == ' ' || *p == '\t')) break;
        char ch = *p++;
        if(ch == '\\') 
        {
            ch = *p++;
            if(ch == 'n') ch = '\n';
            else if(ch != '\\' && ch != '"') return NULL;
        }
        *out++ = ch;
    }
    if(quoted && *p++ != '"') return NULL;
    if(*p && *p != ' ' && *p != '\t') return NULL;
    *next = skip_space(p);
    *out = 0;
    return value;
}

/* 1 = send, 0 = handled locally, -1 = quit, 2 = show the clock. */
int cli_command(char *line, msg_t *m)
{
    char *name = skip_space(line);
    if(!*name) return 0;
    char *p = name + strcspn(name, " \t");
    if(*p) *p++ = 0;
    p = skip_space(p);
    for(char *q = name; *q; ++q) *q = (char)toupper((unsigned char)*q);
    if(!*p && !strcmp(name, "QUIT")) return -1;
    if(!*p && !strcmp(name, "TIME")) return 2;
    if(!*p && !strcmp(name, "HELP")) 
    { 
        help(); 
        return 0; 
    }

    size_t i = 0, count = sizeof(commands)/sizeof(commands[0]);
    while(i < count && strcmp(name, commands[i].name)) ++i;
    if(i == count) 
    {
        fputs("Unknown command. Type help for the list.\n", stderr);
        return 0;
    }

    *m = (msg_t){.kind = MSG_CMD};
    strcpy(m->name, name);
    int valid = 1;
    while(*p) 
    {
        char *key = p;
        p += strcspn(p, "= \t");
        if(*p != '=') 
        {
            valid = 0;
            break;
        }
        *p++ = 0;
        char *value = read_value(p, &p);
        if(!value || msg_get(m, key) || msg_set(m, key, value)) 
        {
            valid = 0;
            break;
        }
    }
    /* The server requires scheduled_start; 0 means "eligible now". */
    if(valid && !strcmp(name, CMD_ITEM_CREATE) && !msg_get(m, "scheduled_start") &&
        msg_set(m, "scheduled_start", "0"))
        valid = 0;
    if(valid) return 1;
    fprintf(stderr, "Invalid fields. Usage: %s %s\n", name, commands[i].arguments);
    return 0;
}
