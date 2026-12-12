#pragma once
// Minimal JSON reader (enough for the GitHub Releases API).
enum { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ };

typedef struct JNode {
    int type;
    char *key;       // member name when inside an object
    char *str;       // J_STR (decoded, UTF-8)
    double num;      // J_NUM / J_BOOL
    struct JNode *child, *next;
} JNode;

JNode *json_parse(const char *text);
void json_free(JNode *n);
JNode *json_get(JNode *obj, const char *key);
const char *json_str(JNode *obj, const char *key, const char *def);
int json_bool(JNode *obj, const char *key);
