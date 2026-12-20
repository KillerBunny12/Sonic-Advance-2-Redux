#pragma once
// GitHub Releases: what versions exist and what changed in each.
#define GH_OWNER "KillerBunny12"
#define GH_REPO "Sonic-Advance-2-Redux"
#define GH_PAGE "https://github.com/" GH_OWNER "/" GH_REPO

typedef struct {
    char tag[48];      // "v1.2.0"
    char ver[32];      // "1.2.0"
    int v[3];
    char date[32];     // "2026-12-12"
    char html[256];    // release page
    char zip[256];     // source zipball
    char launcher[384]; // launcher exe asset (optional)
    int lv[3];          // that launcher's version, from its file name ("Redux.Launcher.1.1.0.exe"); 0.0.0 if it has none
    char *body;        // markdown release notes
} Rel;

enum { REL_IDLE, REL_CHECKING, REL_OK, REL_FAILED };

typedef struct {
    volatile int state;
    char err[256];
    int n;
    Rel r[40]; // newest first
} RelList;

extern RelList rel;

void rel_check(void);  // starts a background check (no-op if one is running)
int ver_parse(const char *s, int v[3]);
int ver_cmp(const int a[3], const int b[3]);
// Index of the release with this version, or -1.
int rel_find(const char *ver);
// Bullets under "## <section>" (any heading level, case-insensitive) of a release body.
int rel_section(const Rel *r, const char *section, char items[][200], int max);

// Markdown lines for display
enum { ML_HEAD, ML_BULLET, ML_TEXT, ML_GAP };
typedef struct {
    int kind;
    char text[400];
} MdLine;
int md_lines(const char *body, MdLine *out, int max);
