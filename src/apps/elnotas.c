/* Escriptori — paquet «ElNotas»: les notes d'ElNotas (github.com/IldarTashtekov/ElNotas, llicència ISC) al lector.
   Llegeix i escriu el mateix format de còpia (.json) que la web: notes amb caselles niades, contextos, calendari amb
   esdeveniments i rutines, i diagrames amb pòsits i línies. La còpia porta un fitxer JSON per entitat; el paquet els
   conserva sencers (també els camps i fitxers que no coneix) i només toca el que es canvia aquí, com faria la web:
   cada canvi posa updatedAt i una revision nova. Les dades del lector es guarden en el mateix format de còpia. */
#define ESC_MODULE
#include "../mod.h"
#include <sys/time.h>
#include <unistd.h>

enum { V_HOME, V_CTX, V_NOTE, V_LINE, V_NOTEMENU, V_NOTECTX, V_DIAGRAM, V_DAY, V_EVENT, V_ROUTINE, V_DATA, V_CTXMENU, V_NODE, V_REL, V_DIAMENU };
enum {
  A_TAB = 100, A_DATA, A_OPENCTX, A_NEWCTX, A_OPENITEM, A_NEWNOTE, A_TOGGLE, A_LINE, A_ADDBOX, A_ADDTEXT,
  A_L_EDIT, A_L_BELOW, A_L_CHILD, A_L_CONVERT, A_L_UP, A_L_DOWN, A_L_IN, A_L_OUT, A_L_DEL, A_L_LINK,
  A_NOTEMENU, A_N_RENAME, A_N_DEL, A_N_CTX, A_CTXTOGGLE, A_CTXMENU, A_C_RENAME, A_C_DEL,
  A_MONTH, A_DAY, A_DAYSTEP, A_NEWEVENT, A_EVENT, A_E_TITLE, A_E_TIME, A_E_DAY, A_E_DEL,
  A_RTOGGLE, A_WEEK, A_NEWROUT, A_ROUT, A_R_RENAME, A_R_GOAL, A_R_DEL, A_EXPORT, A_IMPORT, A_ZOOM, A_TODAY,
  A_NEWDIA, A_D_ADD, A_D_CELL, A_D_NODE, A_D_CANCEL, A_D_MENU, A_P_TEXT, A_P_DONE, A_P_MOVE, A_P_LINK, A_P_DEL, A_P_REL,
  A_R2_LABEL, A_R2_DIR, A_R2_SWAP, A_R2_DEL, A_DM_RENAME, A_DM_DEL, A_DM_CTX, A_E_NOTIME, A_R_NOGOAL
};
enum { TAB_NOTES, TAB_CAL, TAB_ROUT };
#define STORE CFG "escriptori_elnotas.json"            /* les dades del lector, en format de còpia */
#define STATEF CFG "escriptori_elnotas_estat.txt"      /* quan s'ha importat i exportat, i si hi ha canvis */
#define FOLDER FLASHDIR "/ElNotas"                     /* carpeta de la memòria per a les còpies */
#define SCHEMA 2                                       /* CURRENT_SCHEMA_VERSION de la web */
#define BACKUP_VER 2                                   /* BACKUP_VERSION de la web */
#define NODAY (-1000000000L)
static const char *WD1[7] = { "dl", "dt", "dc", "dj", "dv", "ds", "dg" };            /* setmana de dilluns a diumenge */

/* ═══════════════════════════ JSON ═══════════════════════════
   Arbre genèric: conserva l'ordre de les claus i els números tal com venien, i s'escriu com JSON.stringify(x, null, 2). */
enum { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ };
typedef struct J { int t, b, n, cap; char *s; char **k; struct J **v; } J;
typedef struct { char *p; int n, cap; } Buf;
static void sb_put(Buf *b, const char *s, int n) {
  if (b->n + n + 1 > b->cap) {
    int c = b->cap ? b->cap : 256; char *q;
    while (c < b->n + n + 1) c *= 2;
    if (!(q = (char *)realloc(b->p, (size_t)c))) return;
    b->p = q; b->cap = c;
  }
  memcpy(b->p + b->n, s, (size_t)n); b->n += n; b->p[b->n] = 0;
}
static void sb_s(Buf *b, const char *s) { sb_put(b, s, (int)strlen(s)); }
static void sb_c(Buf *b, char c) { sb_put(b, &c, 1); }
static void sb_utf8(Buf *b, unsigned long c) {
  char t[4]; int n;
  if (c < 0x80) { t[0] = (char)c; n = 1; }
  else if (c < 0x800) { t[0] = (char)(0xC0 | (c >> 6)); t[1] = (char)(0x80 | (c & 0x3F)); n = 2; }
  else if (c < 0x10000) { t[0] = (char)(0xE0 | (c >> 12)); t[1] = (char)(0x80 | ((c >> 6) & 0x3F)); t[2] = (char)(0x80 | (c & 0x3F)); n = 3; }
  else { t[0] = (char)(0xF0 | (c >> 18)); t[1] = (char)(0x80 | ((c >> 12) & 0x3F)); t[2] = (char)(0x80 | ((c >> 6) & 0x3F)); t[3] = (char)(0x80 | (c & 0x3F)); n = 4; }
  sb_put(b, t, n);
}
static char *xstrdup(const char *s) { size_t n = strlen(s) + 1; char *p = (char *)malloc(n); if (p) memcpy(p, s, n); return p; }
static J *jnew(int t) { J *j = (J *)calloc(1, sizeof(J)); if (j) j->t = t; return j; }
static void jfree(J *j) {
  int i;
  if (!j) return;
  for (i = 0; i < j->n; i++) { if (j->k) free(j->k[i]); jfree(j->v[i]); }
  free(j->k); free(j->v); free(j->s); free(j);
}
static void jpush(J *j, const char *key, J *v) {
  if (j->n == j->cap) {
    int c = j->cap ? j->cap * 2 : 4;
    J **nv = (J **)realloc(j->v, sizeof(J *) * (size_t)c);
    if (!nv) { jfree(v); return; }
    j->v = nv;
    if (j->t == J_OBJ) { char **nk = (char **)realloc(j->k, sizeof(char *) * (size_t)c); if (!nk) { jfree(v); return; } j->k = nk; }
    j->cap = c;
  }
  if (j->t == J_OBJ) j->k[j->n] = xstrdup(key ? key : "");
  j->v[j->n++] = v;
}
static void jins(J *a, int i, J *v) {                    /* insereix a la posició i d'una llista */
  int k;
  jpush(a, NULL, v);
  if (i < 0 || i >= a->n - 1) return;
  for (k = a->n - 1; k > i; k--) a->v[k] = a->v[k - 1];
  a->v[i] = v;
}
static J *jtake(J *a, int i) {                           /* treu l'element i d'una llista sense alliberar-lo */
  J *v; int k;
  if (!a || i < 0 || i >= a->n) return NULL;
  v = a->v[i];
  for (k = i; k < a->n - 1; k++) { a->v[k] = a->v[k + 1]; if (a->k) a->k[k] = a->k[k + 1]; }
  a->n--;
  return v;
}
static J *jget(J *o, const char *key) {
  int i;
  if (!o || o->t != J_OBJ) return NULL;
  for (i = 0; i < o->n; i++) if (!strcmp(o->k[i], key)) return o->v[i];
  return NULL;
}
static void jset(J *o, const char *key, J *v) {          /* substitueix al seu lloc o afegeix al final */
  int i;
  if (!v) return;
  if (!o || o->t != J_OBJ) { jfree(v); return; }
  for (i = 0; i < o->n; i++) if (!strcmp(o->k[i], key)) { jfree(o->v[i]); o->v[i] = v; return; }
  jpush(o, key, v);
}
static void jdel(J *o, const char *key) {
  int i;
  if (!o || o->t != J_OBJ) return;
  for (i = 0; i < o->n; i++) if (!strcmp(o->k[i], key)) { char *k = o->k[i]; jfree(jtake(o, i)); free(k); return; }
}
static J *jstr(const char *s) { J *j = jnew(J_STR); if (j) j->s = xstrdup(s ? s : ""); return j; }
static J *jnum(long long x) { char t[32]; J *j = jnew(J_NUM); snprintf(t, sizeof(t), "%lld", x); if (j) j->s = xstrdup(t); return j; }
static J *jbool(int b) { J *j = jnew(J_BOOL); if (j) j->b = !!b; return j; }
static const char *gs(J *o, const char *k) { J *v = jget(o, k); return v && v->t == J_STR ? v->s : NULL; }
static const char *gsd(J *o, const char *k) { const char *s = gs(o, k); return s ? s : ""; }
static int gb(J *o, const char *k) { J *v = jget(o, k); return v && v->t == J_BOOL && v->b; }
static double gn(J *o, const char *k, double d) { J *v = jget(o, k); return v && v->t == J_NUM ? atof(v->s) : d; }
static J *ga(J *o, const char *k) { J *v = jget(o, k); return v && v->t == J_ARR ? v : NULL; }
static J *go(J *o, const char *k) { J *v = jget(o, k); return v && v->t == J_OBJ ? v : NULL; }

static void jws(const char **p) { while (**p == ' ' || **p == '\t' || **p == '\n' || **p == '\r') (*p)++; }
static int hex4(const char *p) {
  int i, v = 0;
  for (i = 0; i < 4; i++) {
    char c = p[i]; v <<= 4;
    if (c >= '0' && c <= '9') v |= c - '0'; else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10; else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10; else return -1;
  }
  return v;
}
static char *jparse_str(const char **p) {                /* *p és a la cometa d'obertura */
  Buf b = { 0, 0, 0 }; const char *s = *p + 1;
  while (*s && *s != '"') {
    if (*s == '\\') {
      s++;
      switch (*s) {
        case '"': case '\\': case '/': sb_c(&b, *s); s++; break;
        case 'b': sb_c(&b, '\b'); s++; break;
        case 'f': sb_c(&b, '\f'); s++; break;
        case 'n': sb_c(&b, '\n'); s++; break;
        case 'r': sb_c(&b, '\r'); s++; break;
        case 't': sb_c(&b, '\t'); s++; break;
        case 'u': {
          int c = hex4(s + 1); unsigned long cp;
          if (c < 0) goto fail;
          s += 5; cp = (unsigned long)c;
          if (c >= 0xD800 && c <= 0xDBFF && s[0] == '\\' && s[1] == 'u') {
            int c2 = hex4(s + 2);
            if (c2 >= 0xDC00 && c2 <= 0xDFFF) { cp = 0x10000 + ((unsigned long)(c - 0xD800) << 10) + (unsigned long)(c2 - 0xDC00); s += 6; }
          }
          sb_utf8(&b, cp); break;
        }
        default: goto fail;
      }
    } else { if ((unsigned char)*s < 0x20) goto fail; sb_c(&b, *s++); }
  }
  if (*s != '"') goto fail;
  *p = s + 1;
  return b.p ? b.p : xstrdup("");
fail:
  free(b.p);
  return NULL;
}
static J *jval(const char **p, int d) {
  J *j;
  jws(p);
  if (d > 100) return NULL;
  switch (**p) {
    case '{': case '[': {
      int obj = **p == '{';
      j = jnew(obj ? J_OBJ : J_ARR); (*p)++; jws(p);
      if (**p == (obj ? '}' : ']')) { (*p)++; return j; }
      for (;;) {
        char *k = NULL; J *v;
        jws(p);
        if (obj) {
          if (**p != '"' || !(k = jparse_str(p))) break;
          jws(p);
          if (**p != ':') { free(k); break; }
          (*p)++;
        }
        if (!(v = jval(p, d + 1))) { free(k); break; }
        jpush(j, k, v); free(k);
        jws(p);
        if (**p == ',') { (*p)++; continue; }
        if (**p == (obj ? '}' : ']')) { (*p)++; return j; }
        break;
      }
      jfree(j); return NULL;
    }
    case '"': { char *s = jparse_str(p); if (!s) return NULL; j = jnew(J_STR); j->s = s; return j; }
    case 't': if (!strncmp(*p, "true", 4)) { *p += 4; return jbool(1); } return NULL;
    case 'f': if (!strncmp(*p, "false", 5)) { *p += 5; return jbool(0); } return NULL;
    case 'n': if (!strncmp(*p, "null", 4)) { *p += 4; return jnew(J_NULL); } return NULL;
    default: {
      const char *s = *p; char *e;
      if (*s != '-' && (*s < '0' || *s > '9')) return NULL;
      strtod(s, &e);
      if (e == s) return NULL;
      j = jnew(J_NUM); j->s = (char *)malloc((size_t)(e - s) + 1);
      memcpy(j->s, s, (size_t)(e - s)); j->s[e - s] = 0; *p = e;
      return j;
    }
  }
}
static J *jparse(const char *s) {
  const char *p = s; J *j;
  if (!s) return NULL;
  if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) p += 3;
  if (!(j = jval(&p, 0))) return NULL;
  jws(&p);
  if (*p) { jfree(j); return NULL; }
  return j;
}
static void jdump_str(Buf *b, const char *s) {
  sb_c(b, '"');
  for (; *s; s++) {
    unsigned char c = (unsigned char)*s; char t[8];
    if (c == '"') sb_s(b, "\\\""); else if (c == '\\') sb_s(b, "\\\\"); else if (c == '\n') sb_s(b, "\\n");
    else if (c == '\r') sb_s(b, "\\r"); else if (c == '\t') sb_s(b, "\\t"); else if (c == '\b') sb_s(b, "\\b"); else if (c == '\f') sb_s(b, "\\f");
    else if (c < 0x20) { snprintf(t, sizeof(t), "\\u%04x", c); sb_s(b, t); }
    else sb_c(b, (char)c);
  }
  sb_c(b, '"');
}
static void jdump(Buf *b, J *j, int d) {                  /* com JSON.stringify(j, null, 2) */
  int i, k;
  if (!j) { sb_s(b, "null"); return; }
  switch (j->t) {
    case J_NULL: sb_s(b, "null"); break;
    case J_BOOL: sb_s(b, j->b ? "true" : "false"); break;
    case J_NUM: sb_s(b, j->s); break;
    case J_STR: jdump_str(b, j->s); break;
    default:
      if (!j->n) { sb_s(b, j->t == J_ARR ? "[]" : "{}"); break; }
      sb_c(b, j->t == J_ARR ? '[' : '{');
      for (i = 0; i < j->n; i++) {
        sb_s(b, i ? ",\n" : "\n");
        for (k = 0; k <= d; k++) sb_s(b, "  ");
        if (j->t == J_OBJ) { jdump_str(b, j->k[i]); sb_s(b, ": "); }
        jdump(b, j->v[i], d + 1);
      }
      sb_c(b, '\n');
      for (k = 0; k < d; k++) sb_s(b, "  ");
      sb_c(b, j->t == J_ARR ? ']' : '}');
  }
}

/* ═══════════════════════════ hores, dies i identificadors ═══════════════════════════ */
static long long now_ms(void) { struct timeval tv; gettimeofday(&tv, NULL); return (long long)tv.tv_sec * 1000 + tv.tv_usec / 1000; }
static const char *uuid(void) {                          /* com el CryptoIdGenerator de la web: UUID v4 */
  static char o[40]; static int seeded; unsigned char r[16]; int i; FILE *f = fopen("/dev/urandom", "rb");
  if (!f || fread(r, 1, 16, f) != 16) {
    if (!seeded) { srand((unsigned)(time(NULL) ^ (getpid() << 16))); seeded = 1; }
    for (i = 0; i < 16; i++) r[i] = (unsigned char)(rand() >> 4);
  }
  if (f) fclose(f);
  r[6] = (unsigned char)((r[6] & 0x0f) | 0x40); r[8] = (unsigned char)((r[8] & 0x3f) | 0x80);
  snprintf(o, sizeof(o), "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
           r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8], r[9], r[10], r[11], r[12], r[13], r[14], r[15]);
  return o;
}
/* dies des de l'1-1-1970 (algorisme de Hinnant, el mateix que la web) */
static long dnum(int y, int m, int d) {
  long era; unsigned yoe, doy, doe;
  y -= m <= 2;
  era = (y >= 0 ? y : y - 399) / 400;
  yoe = (unsigned)(y - era * 400);
  doy = (unsigned)((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1);
  doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (long)doe - 719468;
}
static void dcivil(long z, int *y, int *m, int *d) {
  long era, yy; unsigned doe, yoe, doy, mp;
  z += 719468;
  era = (z >= 0 ? z : z - 146096) / 146097;
  doe = (unsigned)(z - era * 146097);
  yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  yy = (long)yoe + era * 400;
  doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  mp = (5 * doy + 2) / 153;
  *d = (int)(doy - (153 * mp + 2) / 5 + 1);
  *m = (int)(mp < 10 ? mp + 3 : mp - 9);
  *y = (int)(yy + (*m <= 2));
}
static long today_n(void) { time_t t = time(NULL); struct tm *tm = localtime(&t); return dnum(tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday); }
static void dstr(long n, char *o) { int y, m, d; dcivil(n, &y, &m, &d); snprintf(o, 11, "%04d-%02d-%02d", y, m, d); }
static long dparse(const char *s) {
  int y, m, d;
  if (!s || strlen(s) != 10 || s[4] != '-' || s[7] != '-' || sscanf(s, "%4d-%2d-%2d", &y, &m, &d) != 3) return NODAY;
  if (y < 1 || m < 1 || m > 12 || d < 1 || d > days_in_month(y, m - 1)) return NODAY;
  return dnum(y, m, d);
}
static int dow(long n) { return (int)(((n + 3) % 7 + 7) % 7); }     /* 0 = dilluns */
static void dlong(long n, char *o, int sz) {             /* «dimarts, 8 de desembre» */
  int y, m, d; dcivil(n, &y, &m, &d);
  snprintf(o, (size_t)sz, "%s, %d %s", WDAY[(dow(n) + 1) % 7], d, MONTH[m - 1]);
}
static int valid_time(const char *s) { return s && strlen(s) == 5 && s[2] == ':' && s[0] >= '0' && s[0] <= '2' && s[1] >= '0' && s[1] <= '9' && s[3] >= '0' && s[3] <= '5' && s[4] >= '0' && s[4] <= '9' && atoi(s) <= 23; }

/* ═══════════════════════════ el magatzem: un fitxer JSON per entitat ═══════════════════════════ */
enum { K_OTHER, K_MANIFEST, K_NOTE, K_DIAGRAM, K_CONTEXT, K_EVENT, K_ROUTINE };
static const char *KDIR[] = { "", "", "notes/", "diagrams/", "contexts/", "events/", "routines/" };
typedef struct { char *path; J *e; char *raw; int kind; } EFile;   /* e: l'entitat; raw: el text, si no s'entén */
typedef struct { EFile *f; int n, cap; J *ui; } Db;
static Db db;
static int loaded, changed;
static long long stImport, stExport; static char stImportName[160];
static void db_free(Db *d) {
  int i;
  for (i = 0; i < d->n; i++) { free(d->f[i].path); jfree(d->f[i].e); free(d->f[i].raw); }
  free(d->f); jfree(d->ui); memset(d, 0, sizeof(*d));
}
static void db_add(Db *d, const char *path, J *e, const char *raw, int kind) {
  if (d->n == d->cap) { int c = d->cap ? d->cap * 2 : 64; EFile *nf = (EFile *)realloc(d->f, sizeof(EFile) * (size_t)c); if (!nf) { jfree(e); return; } d->f = nf; d->cap = c; }
  d->f[d->n].path = xstrdup(path); d->f[d->n].e = e; d->f[d->n].raw = raw ? xstrdup(raw) : NULL; d->f[d->n].kind = kind; d->n++;
}
static int kind_of(const char *path) {
  int k; size_t n = strlen(path);
  if (!strcmp(path, "manifest.json")) return K_MANIFEST;
  for (k = K_NOTE; k <= K_ROUTINE; k++) {
    size_t l = strlen(KDIR[k]);
    if (n > l + 5 && !strncmp(path, KDIR[k], l) && !strcmp(path + n - 5, ".json") && !memchr(path + l, '/', n - l - 5)) return k;
  }
  return K_OTHER;
}
/* la forma mínima perquè el paquet la pugui fer servir (la resta del contingut es conserva igual) */
static int valid_lines(J *a, int nested) {
  int i;
  if (!a || a->t != J_ARR) return 0;
  for (i = 0; i < a->n; i++) {
    J *l = a->v[i]; const char *t = gs(l, "type");
    if (!gs(l, "id") || !gs(l, "text") || !t) return 0;
    if (!strcmp(t, "text")) { if (nested) return 0; continue; }
    if (strcmp(t, "checkbox") || !jget(l, "checked") || jget(l, "checked")->t != J_BOOL || !valid_lines(ga(l, "children"), 1)) return 0;
  }
  return 1;
}
static int valid_entity(int k, J *e) {
  if (!e || e->t != J_OBJ) return 0;
  if (k == K_MANIFEST) return 1;
  if (!gs(e, "id")) return 0;
  switch (k) {
    case K_NOTE: return gs(e, "name") && valid_lines(ga(e, "content"), 0);
    case K_DIAGRAM: return gs(e, "name") && go(e, "nodes") && go(e, "relations");
    case K_CONTEXT: return gs(e, "name") && ga(e, "items");
    case K_EVENT: return gs(e, "title") && dparse(gs(e, "day")) != NODAY;
    case K_ROUTINE: return gs(e, "name") && ga(e, "days");
  }
  return 0;
}
/* una còpia (ja llegida) → magatzem nou; si no es pot, deixa el motiu a err */
static int db_from_backup(J *bk, Db *out, char *err, int esz) {
  J *files, *v; int i, ver; Db d; memset(&d, 0, sizeof(d));
  if (!bk || bk->t != J_OBJ || strcmp(gsd(bk, "app"), "elnotas")) { snprintf(err, (size_t)esz, "Aquest fitxer no és una còpia d'ElNotas."); return 0; }
  v = jget(bk, "backupVersion");
  if (!v || v->t != J_NUM || (ver = atoi(v->s)) < 1) { snprintf(err, (size_t)esz, "La còpia no diu de quina versió és."); return 0; }
  if (ver > BACKUP_VER) { snprintf(err, (size_t)esz, "La còpia és d'una versió d'ElNotas més nova que aquest paquet. Actualitza el paquet."); return 0; }
  if (!(files = go(bk, "files"))) { snprintf(err, (size_t)esz, "La còpia no té fitxers."); return 0; }
  for (i = 0; i < files->n; i++) if (files->v[i]->t != J_STR) { snprintf(err, (size_t)esz, "Un dels fitxers de la còpia no és text."); return 0; }
  for (i = 0; i < files->n; i++) {
    if (!strcmp(files->k[i], "manifest.json")) {
      J *m = jparse(files->v[i]->s); int sv = (int)gn(m, "schemaVersion", SCHEMA); jfree(m);
      if (sv > SCHEMA) { snprintf(err, (size_t)esz, "Les notes d'aquesta còpia són d'una versió d'ElNotas més nova. Actualitza el paquet."); return 0; }
      if (sv < SCHEMA && sv > 0) { snprintf(err, (size_t)esz, "Còpia d'una versió antiga d'ElNotas: obre-la abans a la web i torna-la a exportar."); return 0; }
    }
  }
  for (i = 0; i < files->n; i++) {
    int k = kind_of(files->k[i]); J *e = k != K_OTHER ? jparse(files->v[i]->s) : NULL;
    if (e && valid_entity(k, e)) db_add(&d, files->k[i], e, NULL, k);
    else { jfree(e); db_add(&d, files->k[i], NULL, files->v[i]->s, K_OTHER); }   /* es conserva tal qual */
  }
  if (ver >= 2) for (i = 0; i < bk->n; i++) if (!strcmp(bk->k[i], "uiState") && bk->v[i]->t != J_NULL) { d.ui = bk->v[i]; bk->v[i] = jnew(J_NULL); }
  *out = d;
  return 1;
}
/* el magatzem → text d'una còpia, com l'exporta la web */
static void db_dump(Buf *b, long long when) {
  int i; char t[40];
  sb_s(b, "{\n  \"app\": \"elnotas\",\n  \"backupVersion\": 2,\n  \"exportedAt\": ");
  snprintf(t, sizeof(t), "%lld", when); sb_s(b, t);
  sb_s(b, ",\n  \"files\": {");
  for (i = 0; i < db.n; i++) {
    sb_s(b, i ? ",\n    " : "\n    ");
    jdump_str(b, db.f[i].path); sb_s(b, ": ");
    if (db.f[i].e) { Buf e = { 0, 0, 0 }; jdump(&e, db.f[i].e, 0); sb_c(&e, '\n'); jdump_str(b, e.p ? e.p : ""); free(e.p); }
    else jdump_str(b, db.f[i].raw ? db.f[i].raw : "");
  }
  sb_s(b, db.n ? "\n  },\n  \"uiState\": " : "},\n  \"uiState\": ");
  if (db.ui) { Buf u = { 0, 0, 0 }; jdump(&u, db.ui, 1); sb_s(b, u.p ? u.p : "null"); free(u.p); } else sb_s(b, "null");
  sb_s(b, "\n}\n");
}
static int write_text(const char *path, const char *s, int n) {
  char tmp[600]; FILE *f;
  snprintf(tmp, sizeof(tmp), "%s.tmp", path);
  if (!(f = fopen(tmp, "wb"))) return 0;
  if (fwrite(s, 1, (size_t)n, f) != (size_t)n) { fclose(f); remove(tmp); return 0; }
  if (fclose(f)) { remove(tmp); return 0; }
  return rename(tmp, path) == 0;
}
static void state_save(void) {
  char t[400]; int n = snprintf(t, sizeof(t), "importat=%lld\nfitxer=%s\nexportat=%lld\ncanvis=%d\n", stImport, stImportName, stExport, changed);
  write_text(STATEF, t, n);
}
static void state_load(void) {
  char *s = read_file(STATEF), *p;
  stImport = stExport = 0; stImportName[0] = 0; changed = 0;
  if (!s) return;
  for (p = s; p && *p; p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL) {
    if (!strncmp(p, "importat=", 9)) stImport = atoll(p + 9);
    else if (!strncmp(p, "exportat=", 9)) stExport = atoll(p + 9);
    else if (!strncmp(p, "canvis=", 7)) changed = atoi(p + 7);
    else if (!strncmp(p, "fitxer=", 7)) { int k = 0; p += 7; while (p[k] && p[k] != '\n' && k < (int)sizeof(stImportName) - 1) { stImportName[k] = p[k]; k++; } stImportName[k] = 0; }
  }
  free(s);
}
static void db_ensure_manifest(void) {
  int i; J *m;
  for (i = 0; i < db.n; i++) if (db.f[i].kind == K_MANIFEST || !strcmp(db.f[i].path, "manifest.json")) return;
  m = jnew(J_OBJ); jpush(m, "schemaVersion", jnum(SCHEMA));
  db_add(&db, "manifest.json", m, NULL, K_MANIFEST);
}
static int db_save(void) {
  Buf b = { 0, 0, 0 }; int ok;
  db_ensure_manifest();
  db_dump(&b, now_ms());
  ok = b.p && write_text(STORE, b.p, b.n);
  free(b.p);
  changed = 1; state_save();
  if (!ok) say("No s'han pogut desar els canvis a la memòria del lector.");
  return ok;
}
static void db_load(void) {
  char *s, err[200]; J *bk;
  if (loaded) return;
  loaded = 1; state_load();
  if (!(s = read_file(STORE))) return;
  bk = jparse(s); free(s);
  if (!db_from_backup(bk, &db, err, sizeof(err))) {
    char bad[300]; snprintf(bad, sizeof(bad), "%s.danyat", STORE); rename(STORE, bad);   /* no es perd: es deixa al costat */
    say("Les notes desades al lector no s'han pogut llegir. S'han apartat a escriptori_elnotas.json.danyat.");
  }
  jfree(bk);
}
/* ── entitats ── */
static J *ent(int kind, const char *id) {
  int i;
  if (!id) return NULL;
  for (i = 0; i < db.n; i++) if (db.f[i].kind == kind && db.f[i].e && !strcmp(gsd(db.f[i].e, "id"), id)) return db.f[i].e;
  return NULL;
}
static void stamp(J *e) { jset(e, "updatedAt", jnum(now_ms())); jset(e, "revision", jstr(uuid())); }
static J *ent_add(int kind, J *e) { char p[200]; snprintf(p, sizeof(p), "%s%s.json", KDIR[kind], gsd(e, "id")); db_add(&db, p, e, NULL, kind); return e; }
static void ent_del(J *e) {
  int i;
  for (i = 0; i < db.n; i++) if (db.f[i].e == e) {
    free(db.f[i].path); jfree(db.f[i].e); free(db.f[i].raw);
    memmove(&db.f[i], &db.f[i + 1], sizeof(EFile) * (size_t)(db.n - i - 1)); db.n--; return;
  }
}
static int count_kind(int k) { int i, n = 0; for (i = 0; i < db.n; i++) n += db.f[i].kind == k; return n; }
/* identificadors interns per passar-los com a enter a les vistes i a les accions */
static char **refs; static int nrefs, caprefs;
static int ref(const char *id) {
  int i;
  for (i = 0; i < nrefs; i++) if (!strcmp(refs[i], id)) return i;
  if (nrefs == caprefs) { int c = caprefs ? caprefs * 2 : 64; char **n = (char **)realloc(refs, sizeof(char *) * (size_t)c); if (!n) return 0; refs = n; caprefs = c; }
  refs[nrefs] = xstrdup(id);
  return nrefs++;
}
static const char *rid(int r) { return r >= 0 && r < nrefs ? refs[r] : ""; }

/* ═══════════════════════════ text de les línies ═══════════════════════════ */
/* treu el marcatge de la web: \x, [text](destí) i els asteriscs d'èmfasi */
static void md_plain(const char *s, char *o, int sz) {
  int n = 0;
  while (*s && n < sz - 1) {
    if (*s == '\\' && s[1] && strchr("\\*[]()#", s[1])) { o[n++] = s[1]; s += 2; continue; }   /* els escapaments de la web */
    if (*s == '[') {
      const char *c = s + 1; int esc = 0;
      while (*c && (esc || *c != ']')) { esc = !esc && *c == '\\'; c++; }
      if (*c == ']' && c[1] == '(' && strchr(c + 2, ')')) {
        const char *q = s + 1;
        while (q < c && n < sz - 1) { if (*q == '\\' && q + 1 < c) q++; o[n++] = *q++; }
        s = strchr(c + 2, ')') + 1; continue;
      }
    }
    if (*s == '*') {
      const char *e = s; while (*e == '*') e++;
      if ((e[0] && e[0] != ' ') || (n > 0 && o[n - 1] != ' ')) { s = e; continue; }
    }
    o[n++] = *s++;
  }
  o[n] = 0;
}
/* el primer enllaç a una nota o un diagrama de la línia: [text](#id) */
static int md_link(const char *s, char *id, int sz) {
  const char *p = strstr(s, "](#"), *e;
  if (!p) return 0;
  p += 3; e = strchr(p, ')');
  if (!e || e - p >= sz || e == p) return 0;
  memcpy(id, p, (size_t)(e - p)); id[e - p] = 0;
  return 1;
}

/* ═══════════════════════════ peces de dibuix ═══════════════════════════ */
static void raised(int x, int y, int w, int h, int r) {
  if (PAL(P_BG) == PAL(P_CARD)) { rcard(x, y, w, h, r, 3, PAL(P_LINE), PAL(P_CARD)); return; }
  rfill(x, y + 5, w, h, r, PAL(P_SHADOW)); rfill(x, y, w, h, r, PAL(P_CARD));
}
static void rbtn(int x, int y, int d, const char *ic, int act, int arg) {
  int s = d / 2;
  raised(x, y, d, d, d / 2);
  ic_path(ic, x + (d - s) / 2, y + (d - s) / 2, s, 2.2, PAL(P_FG), PAL(P_CARD));
  add_hit(x - U / 8, y - U / 8, d + U / 4, d + U / 4, act, arg);
}
static void sec(int x, int y, int w, const char *txt) { SetFont(fSmall, PAL(P_SUB)); DrawTextRect(x, y, w, U, txt, ALIGN_LEFT | VALIGN_MIDDLE | DOTS); }
static void para(int x, int y, int w, int h, const char *t) { SetFont(fText, PAL(P_FG)); DrawTextRect(x, y, w, h, t, ALIGN_LEFT | VALIGN_TOP); }
/* casella: buida, o plena amb la marca */
static void checkbox(int x, int y, int s, int on, int dim, int bg) {
  if (on) { rfill(x, y, s, s, s / 4, dim ? PAL(P_SUB) : PAL(P_FG)); ic_path(IC_CHECK, x + s / 8, y + s / 8, s * 3 / 4, 2.6, PAL(P_CARD), dim ? PAL(P_SUB) : PAL(P_FG)); }
  else rcard(x, y, s, s, s / 4, 3, dim ? PAL(P_LINE) : PAL(P_FG), bg);
}
/* pestanyes de l'inici i el botó rodó de les còpies */
static int tabs(View *v, int y) {
  static const char *T[3] = { "Notes", "Calendari", "Rutines" };
  int h = 2 * U, gap = U / 3, w = SW - U - h - gap, x = U / 2, sw = w / 3, i;
  raised(x, y, w, h, h / 2);
  for (i = 0; i < 3; i++) {
    int sx = x + i * sw, on = i == v->sel;
    if (on) rfill(sx + 5, y + 5, sw - 10, h - 10, (h - 10) / 2, PAL(P_ACC));
    SetFont(fBold, on ? PAL(P_ACCFG) : PAL(P_FG)); DrawTextRect(sx, y, sw, h, T[i], ALIGN_CENTER | VALIGN_MIDDLE);
    add_hit(sx, y - U / 8, sw, h + U / 4, A_TAB, i);
  }
  rbtn(x + w + gap, y, h, IC_UPDOWN, A_DATA, 0);
  return y + h + U / 2;
}
/* llista paginada de files: retorna quantes hi caben per pàgina a partir de y */
static int per_page(int y, int rh) { int n = (BOTTOM - y) / rh; return n < 1 ? 1 : n; }
static void set_pages(View *v, int n, int per) { pages = n > 0 ? (n + per - 1) / per : 1; if (v->page >= pages) v->page = pages - 1; if (v->page < 0) v->page = 0; }

/* ═══════════════════════════ notes i contextos ═══════════════════════════ */
static int note_stats(J *e, int *done) {                 /* caselles totals i fetes */
  J *stack[64]; int idx[64], sp = 0, tot = 0;
  *done = 0;
  if (!(stack[0] = ga(e, "content"))) return 0;
  idx[0] = 0;
  while (sp >= 0) {
    J *a = stack[sp];
    if (idx[sp] >= a->n) { sp--; continue; }
    { J *l = a->v[idx[sp]++];
      if (!strcmp(gsd(l, "type"), "checkbox")) { tot++; *done += gb(l, "checked"); if (ga(l, "children") && sp < 63) { stack[++sp] = ga(l, "children"); idx[sp] = 0; } } }
  }
  return tot;
}
static void note_sub(J *e, char *o, int sz) {
  int done, tot = note_stats(e, &done); J *c = ga(e, "content"); char first[200] = "";
  int i;
  for (i = 0; c && i < c->n; i++) { const char *t = gsd(c->v[i], "text"); if (*t) { md_plain(t, first, sizeof(first)); break; } }
  if (tot) snprintf(o, (size_t)sz, "%d de %d fetes%s%s", done, tot, first[0] ? " · " : "", first);
  else snprintf(o, (size_t)sz, "%s", first[0] ? first : "Nota buida");
}
typedef struct { int kind; J *e; } Item;
static Item items[600]; static int nitems;
static int cmp_recent(const void *a, const void *b) {
  double x = gn(((const Item *)a)->e, "updatedAt", 0), y = gn(((const Item *)b)->e, "updatedAt", 0);
  return x < y ? 1 : x > y ? -1 : 0;
}
static int ctx_hidden(J *c, const char *kind, const char *id) {
  J *h = ga(c, "hidden"); int i;
  for (i = 0; h && i < h->n; i++) if (!strcmp(gsd(h->v[i], "kind"), kind) && !strcmp(gsd(h->v[i], "id"), id)) return 1;
  return 0;
}
/* el que es veu d'un context (c = NULL: totes les notes i els diagrames, de més nou a més antic) */
static void collect_items(J *c) {
  int i;
  nitems = 0;
  if (!c) {
    for (i = 0; i < db.n && nitems < 600; i++) if ((db.f[i].kind == K_NOTE || db.f[i].kind == K_DIAGRAM) && db.f[i].e) { items[nitems].kind = db.f[i].kind; items[nitems].e = db.f[i].e; nitems++; }
    qsort(items, (size_t)nitems, sizeof(Item), cmp_recent);
    return;
  }
  { J *a = ga(c, "items");
    for (i = 0; a && i < a->n && nitems < 600; i++) {
      const char *k = gsd(a->v[i], "kind"), *id = gsd(a->v[i], "id"); int kk = !strcmp(k, "note") ? K_NOTE : !strcmp(k, "diagram") ? K_DIAGRAM : -1; J *e;
      if (kk < 0 || ctx_hidden(c, k, id) || !(e = ent(kk, id))) continue;
      items[nitems].kind = kk; items[nitems].e = e; nitems++;
    } }
}
static J *ctxs[200]; static int nctxs;
static int cmp_name(const void *a, const void *b) { return strcasecmp(gsd(*(J * const *)a, "name"), gsd(*(J * const *)b, "name")); }
static void collect_ctxs(void) {
  int i; nctxs = 0;
  for (i = 0; i < db.n && nctxs < 200; i++) if (db.f[i].kind == K_CONTEXT && db.f[i].e) ctxs[nctxs++] = db.f[i].e;
  qsort(ctxs, (size_t)nctxs, sizeof(J *), cmp_name);
}
static int ctx_has(J *c, const char *kind, const char *id) {
  J *a = ga(c, "items"); int i;
  for (i = 0; a && i < a->n; i++) if (!strcmp(gsd(a->v[i], "kind"), kind) && !strcmp(gsd(a->v[i], "id"), id)) return 1;
  return 0;
}
static int ctx_remove_ref(J *c, const char *kind, const char *id) {   /* com sinReferenciasA: treu-la de items i de hidden */
  const char *L[2] = { "items", "hidden" }; int k, i, any = 0;
  for (k = 0; k < 2; k++) { J *a = ga(c, L[k]); for (i = 0; a && i < a->n; i++) if (!strcmp(gsd(a->v[i], "kind"), kind) && !strcmp(gsd(a->v[i], "id"), id)) { jfree(jtake(a, i)); i--; any = 1; } }
  return any;
}
static J *refobj(const char *kind, const char *id) { J *r = jnew(J_OBJ); jpush(r, "kind", jstr(kind)); jpush(r, "id", jstr(id)); return r; }

/* ── la llista de línies d'una nota, aplanada en ordre de lectura ── */
typedef struct { J *line, *arr, *parent; int idx, depth; } FL;
static FL *fl; static int nfl, capfl;
static void flatten_in(J *arr, J *parent, int depth) {
  int i;
  for (i = 0; arr && i < arr->n; i++) {
    J *l = arr->v[i];
    if (nfl == capfl) { int c = capfl ? capfl * 2 : 128; FL *n = (FL *)realloc(fl, sizeof(FL) * (size_t)c); if (!n) return; fl = n; capfl = c; }
    fl[nfl].line = l; fl[nfl].arr = arr; fl[nfl].parent = parent; fl[nfl].idx = i; fl[nfl].depth = depth; nfl++;
    if (!strcmp(gsd(l, "type"), "checkbox")) flatten_in(ga(l, "children"), l, depth + 1);
  }
}
static void flatten(J *note) { nfl = 0; flatten_in(ga(note, "content"), NULL, 0); }
static int fl_find(const char *id) { int i; for (i = 0; i < nfl; i++) if (!strcmp(gsd(fl[i].line, "id"), id)) return i; return -1; }
static int fl_of(J *line) { int i; for (i = 0; i < nfl; i++) if (fl[i].line == line) return i; return -1; }
static J *new_line(int box, const char *text) {
  J *l = jnew(J_OBJ);
  jpush(l, "type", jstr(box ? "checkbox" : "text")); jpush(l, "id", jstr(uuid())); jpush(l, "text", jstr(text));
  if (box) { jpush(l, "checked", jbool(0)); jpush(l, "children", jnew(J_ARR)); }
  return l;
}
static void note_changed(J *note) { stamp(note); db_save(); }

/* ═══════════════════════════ estat de la interfície ═══════════════════════════ */
static long calMonth = NODAY;                            /* primer dia del mes que es veu al calendari */
static long weekStart = NODAY;                           /* dilluns de la setmana que es veu a les rutines */
static int curNote = -1, curLine = -1, curCtx = -1, curEvent = -1, curRoutine = -1;   /* refs per als diàlegs */
static long curDay;
static char lastTitle[120];
static int isCtxAll(int r) { return r < 0; }

/* ═══════════════════════════ inici ═══════════════════════════ */
static void v_home_notes(View *v, int y) {
  int x = U / 2, w = SW - U, bh = 2 * U + U / 4, bw = (w - U / 3) / 2, rh = 3 * U, per, i, n;
  char sub[120];
  bw = (w - 2 * (U / 3)) / 3;
  button(x, y, bw, bh, "Nova nota", 1, A_NEWNOTE, -1);
  button(x + bw + U / 3, y, bw, bh, "Nou diagrama", 0, A_NEWDIA, -1);
  button(x + 2 * (bw + U / 3), y, bw, bh, "Nou context", 0, A_NEWCTX, 0);
  y += bh + U / 2;
  collect_ctxs();
  n = nctxs + 1; per = per_page(y, rh); set_pages(v, n, per);
  for (i = v->page * per; i < n && i < (v->page + 1) * per; i++, y += rh) {
    if (i == 0) {
      collect_items(NULL);
      snprintf(sub, sizeof(sub), "%d notes · %d diagrames", count_kind(K_NOTE), count_kind(K_DIAGRAM));
      ui_row(x, y, w, rh - U / 4, "Totes les notes", sub, NULL, A_OPENCTX, -1);
    } else {
      J *c = ctxs[i - 1];
      collect_items(c);
      snprintf(sub, sizeof(sub), nitems == 1 ? "%d element" : "%d elements", nitems);
      ui_row(x, y, w, rh - U / 4, gsd(c, "name"), sub, NULL, A_OPENCTX, ref(gsd(c, "id")));
    }
  }
}
static void v_home_empty(int y) {
  int x = U, w = SW - 2 * U, bh = 2 * U + U / 4, is = 4 * U;
  ic_path(IC_ELNOTAS, (SW - is) / 2, y + U, is, 1.5, PAL(P_SUB), PAL(P_BG));
  y += is + 2 * U;
  SetFont(fBig, PAL(P_FG)); DrawTextRect(x, y, w, 2 * U, "Encara no hi ha cap nota", ALIGN_CENTER | VALIGN_MIDDLE); y += 2 * U;
  SetFont(fText, PAL(P_SUB));
  DrawTextRect(x, y, w, 5 * U, "Per portar-hi les de la web: a ElNotas, ⚙ › Datos › Exportar, i copia el fitxer .json a la carpeta ElNotas de la memòria del lector. O comença'n una aquí.", ALIGN_CENTER | VALIGN_TOP);
  y += 5 * U + U / 2;
  button(x, y, w, bh, "Importa una còpia", 1, A_DATA, 0);
  button(x, y + bh + U / 2, w, bh, "Nova nota", 0, A_NEWNOTE, -1);
}
/* calendari del mes: graella de dilluns a diumenge */
static void v_home_cal(View *v, int y) {
  int x = U / 2, w = SW - U, d = 2 * U, cw = w / 7, rows, ch, i, k, yy, mm, dd, first, ndays, gy; long t = today_n(), m0;
  char t2[80];
  (void)v;
  if (calMonth == NODAY) { dcivil(t, &yy, &mm, &dd); calMonth = dnum(yy, mm, 1); }
  m0 = calMonth; dcivil(m0, &yy, &mm, &dd); ndays = days_in_month(yy, mm - 1); first = dow(m0);
  rbtn(x, y, d, IC_BACK, A_MONTH, -1);
  rbtn(x + w - d, y, d, IC_FORWARD, A_MONTH, 1);
  snprintf(t2, sizeof(t2), "%s de %d", MONTHN[mm - 1], yy);
  SetFont(fBig, PAL(P_FG)); DrawTextRect(x + d + U / 3, y, w - 2 * d - 2 * U / 3, d, t2, ALIGN_CENTER | VALIGN_MIDDLE);
  add_hit(x + d + U, y, w - 2 * d - 2 * U, d, A_TODAY, 0);
  y += d + U / 2;
  for (i = 0; i < 7; i++) { SetFont(fSmall, PAL(P_SUB)); DrawTextRect(x + i * cw, y, cw, U, WD1[i], ALIGN_CENTER | VALIGN_MIDDLE); }
  y += U + U / 4;
  rows = (first + ndays + 6) / 7;
  ch = (BOTTOM - y) / rows; if (ch > 4 * U) ch = 4 * U;
  ui_card(x, y, w, rows * ch, UI_LINE);
  gy = y;
  for (k = 1; k < rows; k++) DrawLine(x + U / 4, gy + k * ch, x + w - U / 4, gy + k * ch, PAL(P_LINE));
  for (i = 0; i < ndays; i++) {
    long n = m0 + i; int c = (first + i) % 7, r = (first + i) / 7, cx = x + c * cw, cy = gy + r * ch, ne = 0, j, ty;
    char num[8], ds[11];
    dstr(n, ds); snprintf(num, sizeof(num), "%d", i + 1);
    if (n == t) { disc(cx + cw / 2, cy + U * 3 / 4 + 2, U * 3 / 5, PAL(P_ACC)); SetFont(fBold, PAL(P_ACCFG)); }
    else SetFont(n < t ? fText : fBold, n < t ? PAL(P_SUB) : PAL(P_FG));
    DrawTextRect(cx, cy + U / 6, cw, U + U / 4, num, ALIGN_CENTER | VALIGN_MIDDLE);
    ty = cy + U + U / 2;
    for (j = 0; j < db.n; j++) if (db.f[j].kind == K_EVENT && db.f[j].e && !strcmp(gsd(db.f[j].e, "day"), ds)) {
      if (ty + U * 3 / 4 <= cy + ch - U / 8 && (ty + 2 * (U * 3 / 4) <= cy + ch || ne == 0)) {
        char tt[80]; md_plain(gsd(db.f[j].e, "title"), tt, sizeof(tt));
        rfill(cx + 4, ty, cw - 8, U * 3 / 4 - 3, U / 5, PAL(P_TILE));
        SetFont(fSmall, PAL(P_FG)); DrawTextRect(cx + 8, ty, cw - 14, U * 3 / 4 - 3, tt, ALIGN_LEFT | VALIGN_MIDDLE | DOTS);
        ty += U * 3 / 4;
      }
      ne++;
    }
    { int shown = (ty - (cy + U + U / 2)) / (U * 3 / 4);
      if (ne > shown) { snprintf(num, sizeof(num), "+%d", ne - shown); SetFont(fSmall, PAL(P_SUB)); DrawTextRect(cx, cy + ch - U * 3 / 4, cw - 6, U * 3 / 4 - 2, num, ALIGN_RIGHT | VALIGN_MIDDLE); } }
    add_hit(cx, cy, cw, ch, A_DAY, (int)(n - m0));
  }
}
/* ── rutines: ordre de la web (calendarOrder de l'uiState) i arxivades fora ── */
static J *routs[200]; static int nrouts, narch;
static int cmp_id(const void *a, const void *b) { return strcmp(gsd(*(J * const *)a, "id"), gsd(*(J * const *)b, "id")); }
static int in_strarr(J *a, const char *s) { int i; for (i = 0; a && i < a->n; i++) if (a->v[i]->t == J_STR && !strcmp(a->v[i]->s, s)) return 1; return 0; }
static void collect_routs(void) {
  J *all[200], *ord = go(db.ui, "calendarOrder"), *o = ga(ord, "routines"), *ar = ga(ord, "archived"); int n = 0, i, k, used[200];
  for (i = 0; i < db.n && n < 200; i++) if (db.f[i].kind == K_ROUTINE && db.f[i].e) all[n++] = db.f[i].e;
  qsort(all, (size_t)n, sizeof(J *), cmp_id);
  memset(used, 0, sizeof(used)); nrouts = narch = 0;
  for (k = 0; o && k < o->n; k++) for (i = 0; i < n; i++) if (!used[i] && o->v[k]->t == J_STR && !strcmp(o->v[k]->s, gsd(all[i], "id"))) { used[i] = 1; if (in_strarr(ar, gsd(all[i], "id"))) narch++; else routs[nrouts++] = all[i]; }
  for (i = 0; i < n; i++) if (!used[i]) { if (in_strarr(ar, gsd(all[i], "id"))) narch++; else routs[nrouts++] = all[i]; }
}
static int rout_has(J *r, const char *day) { return in_strarr(ga(r, "days"), day); }
static void rout_set(J *r, const char *day, int on) {
  J *a = ga(r, "days"); int i;
  if (!a) return;
  if (on) { if (rout_has(r, day)) return; for (i = 0; i < a->n && a->v[i]->t == J_STR && strcmp(a->v[i]->s, day) < 0; i++) ; jins(a, i, jstr(day)); }
  else for (i = 0; i < a->n; i++) if (a->v[i]->t == J_STR && !strcmp(a->v[i]->s, day)) { jfree(jtake(a, i)); i--; }
  stamp(r); db_save();
}
static int rout_week(J *r, long mon) { int k, n = 0; char ds[11]; for (k = 0; k < 7; k++) { dstr(mon + k, ds); n += rout_has(r, ds); } return n; }
static void v_home_rout(View *v, int y) {
  int x = U / 2, w = SW - U, d = 2 * U, bh = 2 * U + U / 4, nw = w * 34 / 100, cw = (w - nw) / 7, rh = 2 * U + U / 2, per, i, k, s, yy, mm, dd, y2, m2, d2;
  long t = today_n(); char t2[120], ds[11];
  if (weekStart == NODAY) weekStart = t - dow(t);
  dcivil(weekStart, &yy, &mm, &dd); dcivil(weekStart + 6, &y2, &m2, &d2);
  rbtn(x, y, d, IC_BACK, A_WEEK, -1);
  rbtn(x + w - d, y, d, IC_FORWARD, A_WEEK, 1);
  if (mm == m2) snprintf(t2, sizeof(t2), "Del %d al %d %s", dd, d2, MONTH[m2 - 1]); else snprintf(t2, sizeof(t2), "Del %d %s al %d %s", dd, MONTH[mm - 1], d2, MONTH[m2 - 1]);
  SetFont(fBold, PAL(P_FG)); DrawTextRect(x + d + U / 3, y, w - 2 * d - 2 * U / 3, d, t2, ALIGN_CENTER | VALIGN_MIDDLE | DOTS);
  add_hit(x + d + U, y, w - 2 * d - 2 * U, d, A_TODAY, 1);
  y += d + U / 2;
  button(x, y, w, bh, "Nova rutina", 1, A_NEWROUT, 0);
  y += bh + U / 2;
  for (k = 0; k < 7; k++) {
    long n = weekStart + k; int c2;
    dcivil(n, &yy, &mm, &dd); snprintf(t2, sizeof(t2), "%s %d", WD1[k], dd);
    c2 = x + nw + k * cw;
    if (n == t) { rfill(c2 + 4, y, cw - 8, U + U / 4, U / 2, PAL(P_ACC)); SetFont(fBold, PAL(P_ACCFG)); } else SetFont(fSmall, PAL(P_SUB));
    DrawTextRect(c2, y, cw, U + U / 4, t2, ALIGN_CENTER | VALIGN_MIDDLE);
  }
  y += U + U / 2;
  collect_routs();
  if (!nrouts) { para(x, y + U, w, 4 * U, narch ? "Totes les rutines són arxivades (a la web)." : "Encara no hi ha cap rutina. Crea'n una per marcar-la cada dia que la facis."); return; }
  per = per_page(y, rh); set_pages(v, nrouts, per);
  ui_card(x, y, w, (nrouts - v->page * per < per ? nrouts - v->page * per : per) * rh, UI_LINE);
  for (i = v->page * per, s = 0; i < nrouts && i < (v->page + 1) * per; i++, s++) {
    J *r = routs[i]; int ry = y + s * rh, goal = (int)gn(r, "weeklyGoal", 0), done = rout_week(r, weekStart);
    if (s) DrawLine(x + U / 3, ry, x + w - U / 3, ry, PAL(P_LINE));
    SetFont(fBold, PAL(P_FG)); DrawTextRect(x + U / 2, ry + U / 4, nw - U / 2, rh / 2, gsd(r, "name"), ALIGN_LEFT | VALIGN_MIDDLE | DOTS);
    if (goal) snprintf(t2, sizeof(t2), "%d de %d%s", done, goal, done >= goal ? " · fet" : ""); else snprintf(t2, sizeof(t2), done == 1 ? "%d dia" : "%d dies", done);
    SetFont(fSmall, PAL(P_SUB)); DrawTextRect(x + U / 2, ry + rh / 2, nw - U / 2, rh / 2 - U / 4, t2, ALIGN_LEFT | VALIGN_MIDDLE | DOTS);
    add_hit(x, ry, nw, rh, A_ROUT, ref(gsd(r, "id")));
    for (k = 0; k < 7; k++) {
      long n = weekStart + k; int bs = U + U / 4, bx = x + nw + k * cw + (cw - bs) / 2;
      dstr(n, ds);
      checkbox(bx, ry + (rh - bs) / 2, bs, rout_has(r, ds), n > t, PAL(P_CARD));
      if (n <= t || rout_has(r, ds)) add_hit(x + nw + k * cw, ry, cw, rh, A_RTOGGLE, ref(gsd(r, "id")) * 8 + k);
    }
  }
}
static void v_home(View *v) {
  char sub[120]; int y;
  db_load();
  snprintf(sub, sizeof(sub), "%d notes · %d contextos · %d rutines", count_kind(K_NOTE), count_kind(K_CONTEXT), count_kind(K_ROUTINE));
  header("ElNotas", changed ? "Hi ha canvis sense exportar" : sub);
  snprintf(lastTitle, sizeof(lastTitle), "ElNotas");
  y = tabs(v, TOP);
  if (v->sel == TAB_CAL) v_home_cal(v, y);
  else if (v->sel == TAB_ROUT) v_home_rout(v, y);
  else if (!count_kind(K_NOTE) && !count_kind(K_CONTEXT) && !count_kind(K_DIAGRAM)) { pages = 1; v_home_empty(y); }
  else v_home_notes(v, y);
}

/* ═══════════════════════════ un context ═══════════════════════════ */
static void v_ctx(View *v) {
  J *c = isCtxAll(v->a) ? NULL : ent(K_CONTEXT, rid(v->a));
  int x = U / 2, w = SW - U, y = TOP, bh = 2 * U + U / 4, bw = (w - U / 3) / 2, rh = 3 * U, per, i; char sub[200];
  db_load();
  if (!c && !isCtxAll(v->a)) { header("ElNotas", "Aquest context ja no existeix"); return; }
  collect_items(c);
  snprintf(sub, sizeof(sub), nitems == 1 ? "%d element" : "%d elements", nitems);
  header(c ? gsd(c, "name") : "Totes les notes", sub);
  snprintf(lastTitle, sizeof(lastTitle), "%s", c ? gsd(c, "name") : "Totes les notes");
  if (c) bw = (w - 2 * (U / 3)) / 3;
  button(x, y, bw, bh, "Nova nota", 1, A_NEWNOTE, v->a);
  button(x + bw + U / 3, y, bw, bh, "Nou diagrama", 0, A_NEWDIA, v->a);
  if (c) button(x + 2 * (bw + U / 3), y, bw, bh, "Opcions", 0, A_CTXMENU, v->a);
  y += bh + U / 2;
  if (!nitems) { para(x, y + U / 2, w, 3 * U, "Encara no hi ha res en aquest context."); pages = 1; return; }
  per = per_page(y, rh); set_pages(v, nitems, per);
  for (i = v->page * per; i < nitems && i < (v->page + 1) * per; i++, y += rh) {
    J *e = items[i].e; int is = U + U / 4;
    if (items[i].kind == K_NOTE) note_sub(e, sub, sizeof(sub));
    else { J *nd = go(e, "nodes"); snprintf(sub, sizeof(sub), "Diagrama · %d pòsits", nd ? nd->n : 0); }
    ui_row(x, y, w, rh - U / 4, gsd(e, "name"), sub, NULL, A_OPENITEM, ref(gsd(e, "id")) * 2 + (items[i].kind == K_DIAGRAM));
    if (items[i].kind == K_DIAGRAM) ic_path(IC_DIAGRAM, x + w - U / 2 - is - U, y + (rh - U / 4 - is) / 2, is, 2, PAL(P_SUB), PAL(P_CARD));
  }
}
static void v_ctxmenu(View *v) {
  J *c = ent(K_CONTEXT, rid(v->a)); int x = U / 2, w = SW - U, y = TOP, bh = 2 * U + U / 4;
  if (!c) { header("ElNotas", "Aquest context ja no existeix"); return; }
  header(gsd(c, "name"), "Opcions del context");
  button(x, y, w, bh, "Canvia el nom", 0, A_C_RENAME, v->a); y += bh + U / 2;
  button(x, y, w, bh, "Esborra el context", 0, A_C_DEL, v->a); y += bh + U;
  para(x, y, w, 4 * U, "Esborrar un context no esborra les notes que hi ha: continuen a «Totes les notes». Per posar una nota en un context, obre-la i ves a Opcions › Contextos.");
}

/* ═══════════════════════════ una nota ═══════════════════════════ */
static int *pgStart, nPg;                                /* primera línia de cada pàgina */
static int line_h(J *l, int tw) {
  char t[2000]; int h;
  md_plain(gsd(l, "text"), t, sizeof(t));
  if (!t[0]) return strcmp(gsd(l, "type"), "checkbox") ? U + U / 4 : 2 * U;
  SetFont(fText, PAL(P_FG)); h = TextRectHeight(tw, t, ALIGN_LEFT | VALIGN_TOP);
  h += U / 2 + U / 4;
  return h < 2 * U ? 2 * U : h;
}
static void v_note(View *v) {
  J *e = ent(K_NOTE, rid(v->a)); int x = U / 2, w = SW - U, y = TOP, bh = 2 * U + U / 4, bw = (w - 2 * (U / 3)) / 3, ind = U + U / 2, bs = U + U / 8, i, avail, acc;
  char sub[120];
  db_load();
  if (!e) { header("ElNotas", "Aquesta nota ja no existeix"); return; }
  flatten(e);
  { int done, tot = note_stats(e, &done); if (tot) snprintf(sub, sizeof(sub), "%d de %d fetes", done, tot); else snprintf(sub, sizeof(sub), nfl == 1 ? "%d línia" : "%d línies", nfl); }
  header(gsd(e, "name"), sub);
  snprintf(lastTitle, sizeof(lastTitle), "Nota: %s", gsd(e, "name"));
  button(x, y, bw, bh, "+ Casella", 1, A_ADDBOX, v->a);
  button(x + bw + U / 3, y, bw, bh, "+ Text", 0, A_ADDTEXT, v->a);
  button(x + 2 * (bw + U / 3), y, bw, bh, "Opcions", 0, A_NOTEMENU, v->a);
  y += bh + U / 2;
  if (!nfl) { para(x, y + U / 2, w, 4 * U, "La nota és buida. Afegeix-hi una casella o un text; toca una línia per canviar-la."); pages = 1; return; }
  /* pàgines: tantes línies com hi càpiguen */
  avail = BOTTOM - y;
  free(pgStart); pgStart = (int *)malloc(sizeof(int) * (size_t)(nfl + 1)); nPg = 0; acc = avail + 1;
  for (i = 0; i < nfl; i++) {
    int box = !strcmp(gsd(fl[i].line, "type"), "checkbox"), tx = x + fl[i].depth * ind + (box ? bs + U / 3 : 0), h = line_h(fl[i].line, x + w - tx);
    if (acc + h > avail) { pgStart[nPg++] = i; acc = 0; }
    acc += h;
  }
  pgStart[nPg] = nfl;
  pages = nPg; if (v->page >= nPg) v->page = nPg - 1;
  for (i = pgStart[v->page]; i < pgStart[v->page + 1]; i++) {
    J *l = fl[i].line; int box = !strcmp(gsd(l, "type"), "checkbox"), lx = x + fl[i].depth * ind, tx = lx + (box ? bs + U / 3 : 0), h = line_h(l, x + w - tx), on = box && gb(l, "checked");
    char t[2000]; int r = ref(gsd(l, "id"));
    md_plain(gsd(l, "text"), t, sizeof(t));
    if (box) { checkbox(lx, y + U / 4, bs, on, 0, PAL(P_BG)); add_hit(lx - U / 2, y, bs + U, h, A_TOGGLE, r); }
    SetFont(box ? fText : fText, on ? PAL(P_SUB) : PAL(P_FG));
    if (t[0]) DrawTextRect(tx, y + U / 4 + 2, x + w - tx, h - U / 4, t, ALIGN_LEFT | VALIGN_TOP);
    if (on && t[0]) { int sw = StringWidth(t); if (sw > x + w - tx) sw = x + w - tx; if (TextRectHeight(x + w - tx, t, 0) < 2 * U) DrawLine(tx, y + U / 4 + U * 2 / 3, tx + sw, y + U / 4 + U * 2 / 3, PAL(P_SUB)); }
    add_hit(tx, y, x + w - tx, h, A_LINE, r);
    y += h;
  }
}
/* menú d'una línia */
static void v_line(View *v) {
  J *e = ent(K_NOTE, rid(v->a)); int x = U / 2, w = SW - U, y = TOP, bh = 2 * U + U / 4, bw = (w - U / 3) / 2, k, box, nested, hasKids, th;
  char t[2000], lk[120];
  if (!e) { header("ElNotas", "Aquesta nota ja no existeix"); return; }
  flatten(e);
  if ((k = fl_find(rid(v->b))) < 0) { header(gsd(e, "name"), "Aquesta línia ja no hi és"); return; }
  box = !strcmp(gsd(fl[k].line, "type"), "checkbox"); nested = fl[k].parent != NULL; hasKids = box && ga(fl[k].line, "children") && ga(fl[k].line, "children")->n;
  header(box ? "Casella" : "Text", gsd(e, "name"));
  md_plain(gsd(fl[k].line, "text"), t, sizeof(t));
  SetFont(fText, PAL(P_FG)); th = TextRectHeight(w - U, t[0] ? t : "(buida)", 0) + U; if (th > 6 * U) th = 6 * U;
  ui_card(x, y, w, th, UI_SOFT);
  DrawTextRect(x + U / 2, y + U / 2, w - U, th - U, t[0] ? t : "(buida)", ALIGN_LEFT | VALIGN_TOP | DOTS);
  y += th + U / 2;
  button(x, y, w, bh, "Canvia el text", 1, A_L_EDIT, 0); y += bh + U / 3;
  button(x, y, bw, bh, box ? "Casella a sota" : "Text a sota", 0, A_L_BELOW, 0);
  if (box) button(x + bw + U / 3, y, bw, bh, "Subcasella", 0, A_L_CHILD, 0);
  else button(x + bw + U / 3, y, bw, bh, "Fes-la casella", 0, A_L_CONVERT, 0);
  y += bh + U / 3;
  button(x, y, bw, bh, "Puja-la", 0, A_L_UP, 0);
  button(x + bw + U / 3, y, bw, bh, "Baixa-la", 0, A_L_DOWN, 0);
  y += bh + U / 3;
  if (box) {
    button(x, y, bw, bh, "Cap a dins", 0, A_L_IN, 0);
    button(x + bw + U / 3, y, bw, bh, nested ? "Cap a fora" : (hasKids ? "Té subcaselles" : "Fes-la text"), 0, nested ? A_L_OUT : A_L_CONVERT, 0);
    y += bh + U / 3;
  }
  if (md_link(gsd(fl[k].line, "text"), lk, sizeof(lk)) && (ent(K_NOTE, lk) || ent(K_DIAGRAM, lk))) {
    char b[200]; J *dst = ent(K_NOTE, lk) ? ent(K_NOTE, lk) : ent(K_DIAGRAM, lk);
    snprintf(b, sizeof(b), "Obre «%s»", gsd(dst, "name"));
    button(x, y, w, bh, b, 0, A_L_LINK, ref(lk) * 2 + (ent(K_NOTE, lk) == NULL)); y += bh + U / 3;
  }
  button(x, y, w, bh, hasKids ? "Esborra-la amb les subcaselles" : "Esborra-la", 0, A_L_DEL, 0);
}
static void v_notemenu(View *v) {
  J *e = ent(K_NOTE, rid(v->a)); int x = U / 2, w = SW - U, y = TOP, bh = 2 * U + U / 4, i, n = 0; char t[300];
  if (!e) { header("ElNotas", "Aquesta nota ja no existeix"); return; }
  header(gsd(e, "name"), "Opcions de la nota");
  button(x, y, w, bh, "Canvia el nom", 0, A_N_RENAME, v->a); y += bh + U / 2;
  collect_ctxs();
  t[0] = 0;
  for (i = 0; i < nctxs; i++) if (ctx_has(ctxs[i], "note", gsd(e, "id"))) { snprintf(t + strlen(t), sizeof(t) - strlen(t), "%s%s", n ? ", " : "", gsd(ctxs[i], "name")); n++; }
  ui_row(x, y, w, 3 * U, "Contextos", n ? t : "En cap context", NULL, A_N_CTX, v->a); y += 3 * U + U / 2;
  button(x, y, w, bh, "Esborra la nota", 0, A_N_DEL, v->a); y += bh + U;
  { char d[80]; time_t tt = (time_t)(gn(e, "updatedAt", 0) / 1000); struct tm *tm = localtime(&tt);
    snprintf(d, sizeof(d), "Últim canvi: %02d/%02d/%d a les %02d:%02d", tm->tm_mday, tm->tm_mon + 1, tm->tm_year + 1900, tm->tm_hour, tm->tm_min);
    SetFont(fSmall, PAL(P_SUB)); DrawTextRect(x, y, w, U, d, ALIGN_LEFT | VALIGN_MIDDLE); }
}
static void v_notectx(View *v) {                         /* v->b = 0: una nota; 1: un diagrama */
  J *e = ent(v->b ? K_DIAGRAM : K_NOTE, rid(v->a)); const char *kind = v->b ? "diagram" : "note";
  int x = U / 2, w = SW - U, y = TOP, rh = 3 * U, per, i, bh = 2 * U + U / 4;
  if (!e) { header("ElNotas", v->b ? "Aquest diagrama ja no existeix" : "Aquesta nota ja no existeix"); return; }
  header("Contextos", gsd(e, "name"));
  button(x, y, w, bh, v->b ? "Nou context amb aquest diagrama" : "Nou context amb aquesta nota", 0, A_NEWCTX, v->a); y += bh + U / 2;
  collect_ctxs();
  if (!nctxs) { para(x, y, w, 3 * U, "Encara no hi ha cap context."); pages = 1; return; }
  per = per_page(y, rh); set_pages(v, nctxs, per);
  for (i = v->page * per; i < nctxs && i < (v->page + 1) * per; i++, y += rh) {
    int on = ctx_has(ctxs[i], kind, gsd(e, "id"));
    ui_card(x, y, w, rh - U / 4, UI_LINE);
    SetFont(fBold, PAL(P_FG)); DrawTextRect(x + U / 2, y, w - 4 * U, rh - U / 4, gsd(ctxs[i], "name"), ALIGN_LEFT | VALIGN_MIDDLE | DOTS);
    ui_toggle(x + w - U / 2 - 3 * U, y + (rh - U / 4 - U - U / 4) / 2, 3 * U, U + U / 4, on);
    add_hit(x, y, w, rh - U / 4, A_CTXTOGGLE, ref(gsd(ctxs[i], "id")));
  }
}

/* ═══════════════════════════ un diagrama ═══════════════════════════
   Els pòsits es toquen per obrir-ne el menú. Per posar-ne un de nou o moure'l, el llenç es divideix en caselles i es toca
   la casella on ha d'anar; per unir-ne dos, es toca el segon. La posició és la del centre del pòsit, com a la web. */
#define NW 180                                           /* mida aproximada d'un pòsit a la web, en unitats del diagrama */
#define NH 60
static int dmode, dNode = -1, dDia = -1;                  /* 0 normal, 1 posa el pòsit nou, 2 mou dNode, 3 uneix dNode amb un altre */
static char dText[400];
static double vMinx, vMiny, vS, vOx, vOy; static int vAx, vAy, vAw, vAh, vCell, vCols;
static J *dia_nodes(J *e) { return go(e, "nodes"); }
static J *dia_rels(J *e) { return go(e, "relations"); }
static void dia_changed(J *e) { stamp(e); db_save(); }
static void v_diagram(View *v) {
  J *e = ent(K_DIAGRAM, rid(v->a)), *nodes, *rels; int x = U / 2, w = SW - U, y = TOP, bh = 2 * U + U / 4, bw = (w - 2 * (U / 3)) / 3, i, ax, ay, aw, ah, tiles;
  double minx = 1e18, miny = 1e18, maxx = -1e18, maxy = -1e18, s, ox, oy;
  char sub[80];
  if (!e) { header("ElNotas", "Aquest diagrama ja no existeix"); return; }
  if (dDia != v->a || (dmode >= 2 && !jget(dia_nodes(e), rid(dNode)))) { dmode = 0; dDia = v->a; }
  nodes = dia_nodes(e); rels = dia_rels(e);
  snprintf(sub, sizeof(sub), "Diagrama · %d %s", nodes ? nodes->n : 0, nodes && nodes->n == 1 ? "pòsit" : "pòsits");
  header(gsd(e, "name"), sub);
  snprintf(lastTitle, sizeof(lastTitle), "Diagrama: %s", gsd(e, "name"));
  if (!dmode) {
    button(x, y, bw, bh, "+ Pòsit", 1, A_D_ADD, 0);
    button(x + bw + U / 3, y, bw, bh, v->sel ? "Sencer" : "Amplia", 0, A_ZOOM, 0);
    button(x + 2 * (bw + U / 3), y, bw, bh, "Opcions", 0, A_D_MENU, 0);
  } else {
    const char *msg = dmode == 1 ? "Toca on vols posar el pòsit." : dmode == 2 ? "Toca on el vols moure." : "Toca el pòsit amb què el vols unir.";
    ui_card(x, y, w - bw - U / 3, bh, UI_SOLID);
    SetFont(fBold, PAL(P_ACCFG)); DrawTextRect(x + U / 2, y, w - bw - U / 3 - U, bh, msg, ALIGN_LEFT | VALIGN_MIDDLE | DOTS);
    button(x + w - bw, y, bw, bh, "Cancel·la", 0, A_D_CANCEL, 0);
  }
  y += bh + U / 2;
  for (i = 0; nodes && i < nodes->n; i++) {
    double px = gn(nodes->v[i], "positionX", 0), py = gn(nodes->v[i], "positionY", 0);
    if (px < minx) minx = px; if (px > maxx) maxx = px;
    if (py < miny) miny = py; if (py > maxy) maxy = py;
  }
  ax = x; ay = y; aw = w; ah = BOTTOM - y - (v->sel ? U : 0);
  if (!nodes || !nodes->n) { minx = maxx = miny = maxy = 0; }
  minx -= NW; maxx += NW; miny -= NH * 2; maxy += NH * 2;  /* marge al voltant per poder-hi posar pòsits */
  s = aw / (maxx - minx); if (ah / (maxy - miny) < s) s = ah / (maxy - miny);
  if (s > 1.3) s = 1.3;
  tiles = v->sel ? 2 : 1;
  s *= tiles;
  pages = tiles * tiles; if (v->page >= pages) v->page = 0;
  ox = ax + (aw * tiles - (maxx - minx) * s) / 2 - (v->page % tiles) * aw;
  oy = ay + (ah * tiles - (maxy - miny) * s) / 2 - (v->page / tiles) * ah;
  vMinx = minx; vMiny = miny; vS = s; vOx = ox; vOy = oy; vAx = ax; vAy = ay; vAw = aw; vAh = ah;
  ui_card(ax - U / 4, ay - U / 4, aw + U / 2, ah + U / 4, UI_SOFT);
  SetClip(ax, ay + ESC_OY, aw, ah);
  if (dmode == 1 || dmode == 2) {                        /* les caselles on es pot tocar */
    int r, c;
    vCell = 2 * U; vCols = aw / vCell;
    for (r = 0; r < ah / vCell; r++) for (c = 0; c < vCols; c++) {
      int cx = ax + c * vCell + vCell / 2, cy = ay + r * vCell + vCell / 2;
      FillArea(cx - 2, cy - 2, 5, 5, PAL(P_SUB));
    }
  }
  /* línies entre pòsits, amb la fletxa i l'etiqueta */
  for (i = 0; rels && i < rels->n; i++) {
    J *r = rels->v[i], *a = jget(nodes, gsd(r, "from")), *b = jget(nodes, gsd(r, "to"));
    int x1, y1, x2, y2;
    if (!a || !b) continue;
    x1 = (int)(ox + (gn(a, "positionX", 0) - minx) * s); y1 = (int)(oy + (gn(a, "positionY", 0) - miny) * s);
    x2 = (int)(ox + (gn(b, "positionX", 0) - minx) * s); y2 = (int)(oy + (gn(b, "positionY", 0) - miny) * s);
    thick(x1, y1, x2, y2, 3, PAL(P_SUB));
    if (gb(r, "directed")) {
      double ang = atan2(y2 - y1, x2 - x1), d = sqrt((double)(x2 - x1) * (x2 - x1) + (double)(y2 - y1) * (y2 - y1)), back = NH * s / 2 + 6, L = U * 2 / 3;
      int hx, hy;
      if (fabs(cos(ang)) * NH > fabs(sin(ang)) * NW) back = NW * s / 2 / fabs(cos(ang)) + 6; else if (fabs(sin(ang)) > 0.01) back = NH * s / 2 / fabs(sin(ang)) + 6;
      if (back > d / 2) back = d / 2;
      hx = x2 - (int)(cos(ang) * back); hy = y2 - (int)(sin(ang) * back);
      thick(hx, hy, hx - (int)(cos(ang - 0.45) * L), hy - (int)(sin(ang - 0.45) * L), 3, PAL(P_FG));
      thick(hx, hy, hx - (int)(cos(ang + 0.45) * L), hy - (int)(sin(ang + 0.45) * L), 3, PAL(P_FG));
    }
    if (*gsd(r, "label")) {
      char t[200]; int tw, mx = (x1 + x2) / 2, my = (y1 + y2) / 2;
      md_plain(gsd(r, "label"), t, sizeof(t)); SetFont(fSmall, PAL(P_FG)); tw = StringWidth(t); if (tw > 6 * U) tw = 6 * U;
      rfill(mx - tw / 2 - U / 4, my - U / 2, tw + U / 2, U, U / 3, PAL(P_BG));
      DrawTextRect(mx - tw / 2, my - U / 2, tw, U, t, ALIGN_CENTER | VALIGN_MIDDLE | DOTS);
    }
  }
  /* pòsits */
  for (i = 0; nodes && i < nodes->n; i++) {
    J *nd = nodes->v[i]; char t[600]; int bw2 = (int)(NW * s), bhh, cx = (int)(ox + (gn(nd, "positionX", 0) - minx) * s), cy = (int)(oy + (gn(nd, "positionY", 0) - miny) * s), done = gb(nd, "done"), th;
    int sel = dmode >= 2 && !strcmp(gsd(nd, "id"), rid(dNode));
    ifont *f = s >= 1.1 ? fText : fSmall;
    md_plain(gsd(nd, "text"), t, sizeof(t));
    if (bw2 < 3 * U) bw2 = 3 * U;
    SetFont(f, done ? PAL(P_SUB) : PAL(P_FG)); th = TextRectHeight(bw2 - U / 2, t[0] ? t : " ", 0);
    bhh = th + U / 2; if (bhh < (int)(NH * s)) bhh = (int)(NH * s); if (bhh < U + U / 2) bhh = U + U / 2; if (bhh > 5 * U) bhh = 5 * U;
    rfill(cx - bw2 / 2, cy - bhh / 2 + 4, bw2, bhh, U / 3, PAL(P_SHADOW));
    rcard(cx - bw2 / 2, cy - bhh / 2, bw2, bhh, U / 3, sel ? 6 : 2, done ? PAL(P_LINE) : PAL(P_FG), PAL(P_CARD));
    if (done) ic_path(IC_CHECK, cx + bw2 / 2 - U * 3 / 4, cy - bhh / 2 + U / 8, U * 2 / 3, 2.4, PAL(P_SUB), PAL(P_CARD));
    SetFont(f, done ? PAL(P_SUB) : PAL(P_FG));
    DrawTextRect(cx - bw2 / 2 + U / 4, cy - bhh / 2 + U / 4, bw2 - U / 2, bhh - U / 2, t[0] ? t : "…", ALIGN_CENTER | VALIGN_MIDDLE | DOTS);
    if (dmode == 0 || dmode == 3) {                      /* el toc, retallat al llenç */
      int hx0 = cx - bw2 / 2, hy0 = cy - bhh / 2, hx1 = cx + bw2 / 2, hy1 = cy + bhh / 2;
      if (hx0 < ax) hx0 = ax; if (hy0 < ay) hy0 = ay; if (hx1 > ax + aw) hx1 = ax + aw; if (hy1 > ay + ah) hy1 = ay + ah;
      if (hx1 > hx0 && hy1 > hy0) add_hit(hx0, hy0, hx1 - hx0, hy1 - hy0, A_D_NODE, ref(gsd(nd, "id")));
    }
  }
  SetClip(0, 0, SW, ScreenHeight());
  if (dmode == 1 || dmode == 2) {
    int r, c;
    for (r = 0; r < ah / vCell; r++) for (c = 0; c < vCols; c++) add_hit(ax + c * vCell, ay + r * vCell, vCell, vCell, A_D_CELL, r * vCols + c);
  }
  if (!nodes || !nodes->n) { SetFont(fText, PAL(P_SUB)); if (!dmode) DrawTextRect(ax + U, ay + ah / 2 - U, aw - 2 * U, 2 * U, "Encara no hi ha cap pòsit. Prem «+ Pòsit» per afegir-ne un.", ALIGN_CENTER | VALIGN_MIDDLE); }
}
/* menú d'un pòsit */
static void v_node(View *v) {
  J *e = ent(K_DIAGRAM, rid(v->a)), *nd, *rels, *nodes; int x = U / 2, w = SW - U, y = TOP, bh = 2 * U + U / 4, bw = (w - U / 3) / 2, i, th, n = 0; char t[600];
  if (!e || !(nd = jget(nodes = dia_nodes(e), rid(v->b)))) { header("ElNotas", "Aquest pòsit ja no hi és"); return; }
  rels = dia_rels(e);
  header("Pòsit", gsd(e, "name"));
  md_plain(gsd(nd, "text"), t, sizeof(t));
  SetFont(fText, PAL(P_FG)); th = TextRectHeight(w - U, t[0] ? t : "(buit)", 0) + U; if (th > 5 * U) th = 5 * U;
  ui_card(x, y, w, th, UI_SOFT);
  DrawTextRect(x + U / 2, y + U / 2, w - U, th - U, t[0] ? t : "(buit)", ALIGN_LEFT | VALIGN_TOP | DOTS);
  y += th + U / 2;
  button(x, y, bw, bh, "Canvia el text", 1, A_P_TEXT, 0);
  button(x + bw + U / 3, y, bw, bh, gb(nd, "done") ? "Treu-li la marca" : "Marca'l com a fet", 0, A_P_DONE, 0); y += bh + U / 3;
  button(x, y, bw, bh, "Mou-lo", 0, A_P_MOVE, 0);
  button(x + bw + U / 3, y, bw, bh, "Uneix-lo amb un altre", 0, A_P_LINK, 0); y += bh + U / 2;
  for (i = 0; rels && i < rels->n; i++) {
    J *r = rels->v[i], *o; int from = !strcmp(gsd(r, "from"), rid(v->b)), to = !strcmp(gsd(r, "to"), rid(v->b)); char a[300], b[300], lab[200];
    if (!from && !to) continue;
    if (!n++) { sec(x, y, w, "LÍNIES (TOCA'N UNA PER CANVIAR-LA)"); y += U + U / 8; }
    if (y + 3 * U > BOTTOM - bh - U / 2) break;
    o = jget(nodes, gsd(r, from ? "to" : "from"));
    md_plain(gsd(o, "text"), b, sizeof(b));
    snprintf(a, sizeof(a), "%s %s", gb(r, "directed") ? (from ? "→" : "←") : "—", b[0] ? b : "(buit)");
    md_plain(gsd(r, "label"), lab, sizeof(lab));
    ui_row(x, y, w, 3 * U - U / 4, a, lab[0] ? lab : "Sense etiqueta", NULL, A_P_REL, ref(gsd(r, "id")));
    y += 3 * U;
  }
  button(x, BOTTOM - bh, w, bh, "Esborra el pòsit", 0, A_P_DEL, 0);
}
/* menú d'una línia */
static void v_rel(View *v) {
  J *e = ent(K_DIAGRAM, rid(v->a)), *r, *nodes; int x = U / 2, w = SW - U, y = TOP, bh = 2 * U + U / 4; char a[200], b[200], sub[420];
  if (!e || !(r = jget(dia_rels(e), rid(v->b)))) { header("ElNotas", "Aquesta línia ja no hi és"); return; }
  nodes = dia_nodes(e);
  md_plain(gsd(jget(nodes, gsd(r, "from")), "text"), a, sizeof(a)); md_plain(gsd(jget(nodes, gsd(r, "to")), "text"), b, sizeof(b));
  snprintf(sub, sizeof(sub), "%s %s %s", a, gb(r, "directed") ? "→" : "—", b);
  header("Línia", sub);
  { char lab[200]; md_plain(gsd(r, "label"), lab, sizeof(lab)); ui_row(x, y, w, 3 * U - U / 4, "Etiqueta", lab[0] ? lab : "Sense etiqueta", NULL, A_R2_LABEL, 0); y += 3 * U + U / 4; }
  button(x, y, w, bh, gb(r, "directed") ? "Treu-li la fletxa" : "Posa-hi fletxa", 0, A_R2_DIR, 0); y += bh + U / 2;
  button(x, y, w, bh, "Inverteix el sentit", 0, A_R2_SWAP, 0); y += bh + U / 2;
  button(x, y, w, bh, "Esborra la línia", 0, A_R2_DEL, 0);
}
static void v_diamenu(View *v) {
  J *e = ent(K_DIAGRAM, rid(v->a)); int x = U / 2, w = SW - U, y = TOP, bh = 2 * U + U / 4, i, n = 0; char t[300];
  if (!e) { header("ElNotas", "Aquest diagrama ja no existeix"); return; }
  header(gsd(e, "name"), "Opcions del diagrama");
  button(x, y, w, bh, "Canvia el nom", 0, A_DM_RENAME, 0); y += bh + U / 2;
  collect_ctxs(); t[0] = 0;
  for (i = 0; i < nctxs; i++) if (ctx_has(ctxs[i], "diagram", gsd(e, "id"))) { snprintf(t + strlen(t), sizeof(t) - strlen(t), "%s%s", n ? ", " : "", gsd(ctxs[i], "name")); n++; }
  ui_row(x, y, w, 3 * U, "Contextos", n ? t : "En cap context", NULL, A_DM_CTX, 0); y += 3 * U + U / 2;
  button(x, y, w, bh, "Esborra el diagrama", 0, A_DM_DEL, 0);
}

/* ═══════════════════════════ calendari: un dia i un esdeveniment ═══════════════════════════ */
static J *evs[200]; static int nevs;
static int cmp_ev(const void *a, const void *b) {               /* sense hora primer, després per hora */
  const char *x = gs(*(J * const *)a, "time"), *y = gs(*(J * const *)b, "time");
  if (!x && !y) return strcmp(gsd(*(J * const *)a, "title"), gsd(*(J * const *)b, "title"));
  if (!x) return -1; if (!y) return 1;
  return strcmp(x, y);
}
static void collect_evs(long day) {
  char ds[11]; int i;
  dstr(day, ds); nevs = 0;
  for (i = 0; i < db.n && nevs < 200; i++) if (db.f[i].kind == K_EVENT && db.f[i].e && !strcmp(gsd(db.f[i].e, "day"), ds)) evs[nevs++] = db.f[i].e;
  qsort(evs, (size_t)nevs, sizeof(J *), cmp_ev);
}
static void v_day(View *v) {
  long day; int x = U / 2, w = SW - U, y = TOP, d = 2 * U, rh = 2 * U + U / 2, i, n, per, s;
  char ti[80], sub[80], ds[11]; long t = today_n();
  db_load();
  day = curDay = (long)v->b;
  dlong(day, ti, sizeof(ti)); ti[0] = (char)(ti[0] - 32);
  collect_evs(day); collect_routs();
  snprintf(sub, sizeof(sub), "%s%s", day == t ? "Avui · " : day == t + 1 ? "Demà · " : day == t - 1 ? "Ahir · " : "", nevs == 1 ? "1 esdeveniment" : nevs ? "" : "Cap esdeveniment");
  if (nevs > 1) snprintf(sub + strlen(sub), sizeof(sub) - strlen(sub), "%d esdeveniments", nevs);
  header(ti, sub);
  rbtn(x, y, d, IC_BACK, A_DAYSTEP, -1);
  button(x + d + U / 3, y, w - 2 * d - 2 * (U / 3), d, "Nou esdeveniment", 1, A_NEWEVENT, 0);
  rbtn(x + w - d, y, d, IC_FORWARD, A_DAYSTEP, 1);
  y += d + U / 2;
  dstr(day, ds);
  n = nevs + (nrouts ? nrouts + 1 : 0);
  per = per_page(y, rh); set_pages(v, n, per);
  for (i = v->page * per, s = 0; i < n && i < (v->page + 1) * per; i++, s++, y += rh) {
    if (i < nevs) {
      J *ev = evs[i]; char tt[300]; md_plain(gsd(ev, "title"), tt, sizeof(tt));
      ui_row(x, y, w, rh - U / 4, tt, gs(ev, "time") ? gs(ev, "time") : "Tot el dia", NULL, A_EVENT, ref(gsd(ev, "id")));
    } else if (i == nevs) sec(x, y + rh - U - U / 4, w, "RUTINES D'AQUEST DIA");
    else {
      J *r = routs[i - nevs - 1]; int on = rout_has(r, ds), bs = U + U / 4;
      ui_card(x, y, w, rh - U / 4, UI_LINE);
      checkbox(x + U / 2, y + (rh - U / 4 - bs) / 2, bs, on, day > t, PAL(P_CARD));
      SetFont(fBold, PAL(P_FG)); DrawTextRect(x + U / 2 + bs + U / 2, y, w - U - bs - U / 2, rh - U / 4, gsd(r, "name"), ALIGN_LEFT | VALIGN_MIDDLE | DOTS);
      if (day <= t || on) add_hit(x, y, w, rh - U / 4, A_RTOGGLE, ref(gsd(r, "id")) * 8 + 7);
    }
  }
  if (!n) para(x, y + U / 2, w, 3 * U, "Res per a aquest dia.");
}
static void v_event(View *v) {
  J *ev = ent(K_EVENT, rid(v->a)); int x = U / 2, w = SW - U, y = TOP, bh = 2 * U + U / 4; char ti[300], sub[120], dl[80]; long day;
  if (!ev) { header("ElNotas", "Aquest esdeveniment ja no existeix"); return; }
  md_plain(gsd(ev, "title"), ti, sizeof(ti)); day = dparse(gs(ev, "day")); dlong(day, dl, sizeof(dl));
  snprintf(sub, sizeof(sub), "%s · %s", dl, gs(ev, "time") ? gs(ev, "time") : "tot el dia");
  header(ti, sub);
  button(x, y, w, bh, "Canvia el títol", 0, A_E_TITLE, 0); y += bh + U / 2;
  if (gs(ev, "time")) { int bw = (w - U / 3) / 2; button(x, y, bw, bh, "Canvia l'hora", 0, A_E_TIME, 0); button(x + bw + U / 3, y, bw, bh, "Tot el dia", 0, A_E_NOTIME, 0); }
  else button(x, y, w, bh, "Posa-hi hora", 0, A_E_TIME, 0);
  y += bh + U / 2;
  button(x, y, w, bh, "Canvia el dia", 0, A_E_DAY, 0); y += bh + U / 2;
  button(x, y, w, bh, "Esborra l'esdeveniment", 0, A_E_DEL, 0);
}
/* una rutina: objectiu i les últimes cinc setmanes */
static void v_routine(View *v) {
  J *r = ent(K_ROUTINE, rid(v->a)); int x = U / 2, w = SW - U, y = TOP, bh = 2 * U + U / 4, goal, k, c, cw, bs, total; long t = today_n(), mon = t - dow(t) - 28;
  char sub[120], ds[11];
  if (!r) { header("ElNotas", "Aquesta rutina ja no existeix"); return; }
  goal = (int)gn(r, "weeklyGoal", 0); total = ga(r, "days") ? ga(r, "days")->n : 0;
  if (goal) snprintf(sub, sizeof(sub), "Objectiu: %d %s a la setmana · %d dies en total", goal, goal == 1 ? "dia" : "dies", total);
  else snprintf(sub, sizeof(sub), "Sense objectiu setmanal · %d dies en total", total);
  header(gsd(r, "name"), sub);
  sec(x, y, w, "LES ÚLTIMES CINC SETMANES"); y += U + U / 4;
  cw = (w - 4 * U) / 7; bs = U + U / 2;
  for (k = 0; k < 7; k++) { SetFont(fSmall, PAL(P_SUB)); DrawTextRect(x + k * cw, y, cw, U, WD1[k], ALIGN_CENTER | VALIGN_MIDDLE); }
  y += U + U / 8;
  for (c = 0; c < 5; c++) {
    int n = 0; char t2[40];
    for (k = 0; k < 7; k++) {
      long dd = mon + c * 7 + k; int on; dstr(dd, ds); on = rout_has(r, ds); n += on;
      if (dd == t) rcard(x + k * cw + (cw - bs) / 2 - 4, y - 4, bs + 8, bs + 8, U / 3, 2, PAL(P_FG), PAL(P_BG));
      checkbox(x + k * cw + (cw - bs) / 2, y, bs, on, dd > t, PAL(P_BG));
    }
    if (goal) snprintf(t2, sizeof(t2), "%d/%d", n, goal); else snprintf(t2, sizeof(t2), "%d", n);
    SetFont(n >= goal && goal ? fBold : fText, PAL(P_FG)); DrawTextRect(x + 7 * cw, y, 4 * U, bs, t2, ALIGN_RIGHT | VALIGN_MIDDLE);
    y += bs + U / 3;
  }
  y += U / 2;
  button(x, y, w, bh, "Canvia el nom", 0, A_R_RENAME, 0); y += bh + U / 2;
  if (goal) { int bw = (w - U / 3) / 2; button(x, y, bw, bh, "Objectiu setmanal", 0, A_R_GOAL, 0); button(x + bw + U / 3, y, bw, bh, "Sense objectiu", 0, A_R_NOGOAL, 0); }
  else button(x, y, w, bh, "Objectiu setmanal", 0, A_R_GOAL, 0);
  y += bh + U / 2;
  button(x, y, w, bh, "Esborra la rutina", 0, A_R_DEL, 0);
}

/* ═══════════════════════════ còpies: importar i exportar ═══════════════════════════ */
static char bkNames[40][160]; static time_t bkTime[40]; static long bkSize[40]; static int nbk;
static void list_backups(void) {
  DIR *d = opendir(FOLDER); struct dirent *e; char p[600]; struct stat st;
  nbk = 0;
  if (!d) return;
  while ((e = readdir(d)) && nbk < 40) {
    size_t n = strlen(e->d_name);
    if (e->d_name[0] == '.' || n < 6 || strcasecmp(e->d_name + n - 5, ".json")) continue;
    snprintf(p, sizeof(p), "%s/%s", FOLDER, e->d_name);
    if (stat(p, &st) || !S_ISREG(st.st_mode)) continue;
    snprintf(bkNames[nbk], sizeof(bkNames[0]), "%s", e->d_name); bkTime[nbk] = st.st_mtime; bkSize[nbk] = (long)st.st_size; nbk++;
  }
  closedir(d);
  { int i, j; for (i = 0; i < nbk; i++) for (j = i + 1; j < nbk; j++) if (bkTime[j] > bkTime[i]) {   /* la més nova primer */
      char t[160]; time_t tt = bkTime[i]; long ss = bkSize[i];
      memcpy(t, bkNames[i], 160); memcpy(bkNames[i], bkNames[j], 160); memcpy(bkNames[j], t, 160);
      bkTime[i] = bkTime[j]; bkTime[j] = tt; bkSize[i] = bkSize[j]; bkSize[j] = ss; } }
}
static void when(long long ms, char *o, int sz) { time_t t = (time_t)(ms / 1000); struct tm *tm = localtime(&t); snprintf(o, (size_t)sz, "%02d/%02d/%d a les %02d:%02d", tm->tm_mday, tm->tm_mon + 1, tm->tm_year + 1900, tm->tm_hour, tm->tm_min); }
static void v_data(View *v) {
  int x = U / 2, w = SW - U, y = TOP, bh = 2 * U + U / 4, rh = 3 * U, per, i; char t[400], a[60];
  db_load();
  header("Còpies", "Carpeta ElNotas de la memòria del lector");
  snprintf(t, sizeof(t), "Al lector: %d notes, %d contextos, %d diagrames, %d esdeveniments i %d rutines.", count_kind(K_NOTE), count_kind(K_CONTEXT), count_kind(K_DIAGRAM), count_kind(K_EVENT), count_kind(K_ROUTINE));
  para(x, y, w, 2 * U + U / 2, t); y += 2 * U + U / 2;
  SetFont(fSmall, PAL(P_SUB));
  if (stImport) { when(stImport, a, sizeof(a)); snprintf(t, sizeof(t), "Importada el %s (%s).", a, stImportName); DrawTextRect(x, y, w, U, t, ALIGN_LEFT | VALIGN_MIDDLE | DOTS); y += U; }
  if (stExport) { when(stExport, a, sizeof(a)); snprintf(t, sizeof(t), "Última exportació: %s.", a); DrawTextRect(x, y, w, U, t, ALIGN_LEFT | VALIGN_MIDDLE | DOTS); y += U; }
  SetFont(fBold, PAL(P_FG)); DrawTextRect(x, y, w, U + U / 4, changed ? "Hi ha canvis fets al lector que encara no has exportat." : "No hi ha canvis sense exportar.", ALIGN_LEFT | VALIGN_MIDDLE | DOTS);
  y += U + U / 2;
  button(x, y, w, bh, "Exporta una còpia per a la web", 1, A_EXPORT, 0); y += bh + U / 3;
  SetFont(fSmall, PAL(P_SUB));
  DrawTextRect(x, y, w, 2 * U, "A la web: ⚙ › Datos › Importar. Substitueix tot el que hi ha a la web.", ALIGN_LEFT | VALIGN_TOP);
  y += 2 * U;
  sec(x, y, w, "IMPORTA UNA CÒPIA DE LA WEB (⚙ › DATOS › EXPORTAR)"); y += U + U / 4;
  list_backups();
  if (!nbk) { para(x, y, w, 4 * U, "No hi ha cap còpia a la carpeta ElNotas. Copia-hi el fitxer .json que exporta la web, per USB o amb el paquet FTP."); pages = 1; return; }
  per = per_page(y, rh); set_pages(v, nbk, per);
  for (i = v->page * per; i < nbk && i < (v->page + 1) * per; i++, y += rh) {
    struct tm *tm = localtime(&bkTime[i]);
    snprintf(t, sizeof(t), "%02d/%02d/%d %02d:%02d · %ld kB", tm->tm_mday, tm->tm_mon + 1, tm->tm_year + 1900, tm->tm_hour, tm->tm_min, (bkSize[i] + 1023) / 1024);
    ui_row(x, y, w, rh - U / 4, bkNames[i], t, "Importa", A_IMPORT, i);
  }
}
static char impName[160];
static void do_import(void) {
  char p[600], err[200], *s; J *bk; Db nd;
  snprintf(p, sizeof(p), "%s/%s", FOLDER, impName);
  if (!(s = read_file(p))) { say("No s'ha pogut llegir el fitxer."); return; }
  bk = jparse(s); free(s);
  if (!bk) { say("El fitxer no és un JSON vàlid."); return; }
  if (!db_from_backup(bk, &nd, err, sizeof(err))) { jfree(bk); say(err); return; }
  jfree(bk);
  db_free(&db); db = nd;
  db_save();
  stImport = now_ms(); snprintf(stImportName, sizeof(stImportName), "%s", impName); changed = 0; state_save();
  { char m[300]; snprintf(m, sizeof(m), "S'han importat %d notes, %d contextos, %d esdeveniments i %d rutines.", count_kind(K_NOTE), count_kind(K_CONTEXT), count_kind(K_EVENT), count_kind(K_ROUTINE)); say(m); }
  draw(1);
}
static void do_export(void) {
  Buf b = { 0, 0, 0 }; char p[600], m[700]; time_t t = time(NULL); struct tm *tm = localtime(&t); long long ms = now_ms();
  mkdir(FOLDER, 0777);
  snprintf(p, sizeof(p), "%s/elnotas-lector-%04d-%02d-%02d-%02d%02d.json", FOLDER, tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday, tm->tm_hour, tm->tm_min);
  db_ensure_manifest();
  db_dump(&b, ms);
  if (!b.p || !write_text(p, b.p, b.n)) { free(b.p); say("No s'ha pogut escriure la còpia a la carpeta ElNotas."); return; }
  free(b.p);
  stExport = ms; changed = 0; state_save();
  snprintf(m, sizeof(m), "Còpia desada a ElNotas/%s. Passa-la a l'ordinador o al mòbil i importa-la a la web.", strrchr(p, '/') + 1);
  say(m); draw(1);
}

/* ═══════════════════════════ diàlegs (respostes del teclat i confirmacions) ═══════════════════════════ */
static int newNoteCtx = -1;
static char *trim(char *s) { char *e; while (*s == ' ') s++; e = s + strlen(s); while (e > s && e[-1] == ' ') *--e = 0; return s; }
static void on_new_note(const char *t) {
  char buf[400]; char *n; J *e;
  snprintf(buf, sizeof(buf), "%s", t); n = trim(buf);
  if (!*n) return;
  e = jnew(J_OBJ); jpush(e, "id", jstr(uuid())); jpush(e, "name", jstr(n)); jpush(e, "content", jnew(J_ARR)); jpush(e, "updatedAt", jnum(now_ms())); jpush(e, "revision", jstr(uuid()));
  ent_add(K_NOTE, e);
  if (newNoteCtx >= 0) { J *c = ent(K_CONTEXT, rid(newNoteCtx)), *a = ga(c, "items"); if (a) { jpush(a, NULL, refobj("note", gsd(e, "id"))); stamp(c); } }
  db_save();
  push(V_NOTE, ref(gsd(e, "id")), 0, 0, NULL);
}
static int newCtxNote = -1, newCtxKind;                  /* l'element que hi entra (nota o diagrama), si n'hi ha */
static void on_new_ctx(const char *t) {
  char buf[400]; char *n; J *c, *dv;
  snprintf(buf, sizeof(buf), "%s", t); n = trim(buf);
  if (!*n) return;
  c = jnew(J_OBJ); jpush(c, "id", jstr(uuid())); jpush(c, "name", jstr(n));
  dv = jnew(J_OBJ); jpush(dv, "type", jstr("context")); jpush(c, "defaultView", dv);
  jpush(c, "items", jnew(J_ARR));
  if (newCtxNote >= 0 && ent(newCtxKind ? K_DIAGRAM : K_NOTE, rid(newCtxNote))) jpush(ga(c, "items"), NULL, refobj(newCtxKind ? "diagram" : "note", rid(newCtxNote)));
  jpush(c, "updatedAt", jnum(now_ms())); jpush(c, "revision", jstr(uuid()));
  ent_add(K_CONTEXT, c); db_save(); draw(1);
}
static void on_rename_ctx(const char *t) {
  char buf[400]; char *n; J *c = ent(K_CONTEXT, rid(curCtx));
  snprintf(buf, sizeof(buf), "%s", t); n = trim(buf);
  if (!c || !*n || !strcmp(n, gsd(c, "name"))) return;
  jset(c, "name", jstr(n)); stamp(c); db_save(); draw(1);
}
static void on_del_ctx(void) { J *c = ent(K_CONTEXT, rid(curCtx)); if (!c) return; ent_del(c); db_save(); POP(); POP(); draw(1); }
static void on_rename_note(const char *t) {
  char buf[400]; char *n; J *e = ent(K_NOTE, rid(curNote));
  snprintf(buf, sizeof(buf), "%s", t); n = trim(buf);
  if (!e || !*n || !strcmp(n, gsd(e, "name"))) return;
  jset(e, "name", jstr(n)); note_changed(e); draw(1);
}
static void on_del_note(void) {
  J *e = ent(K_NOTE, rid(curNote)); char id[200]; int i;
  if (!e) return;
  snprintf(id, sizeof(id), "%s", gsd(e, "id"));
  ent_del(e);
  for (i = 0; i < db.n; i++) if (db.f[i].kind == K_CONTEXT && db.f[i].e && ctx_remove_ref(db.f[i].e, "note", id)) stamp(db.f[i].e);
  db_save(); POP(); POP(); draw(1);
}
static void on_new_dia(const char *t) {
  char buf[400]; char *n; J *e;
  snprintf(buf, sizeof(buf), "%s", t); n = trim(buf);
  if (!*n) return;
  e = jnew(J_OBJ); jpush(e, "id", jstr(uuid())); jpush(e, "name", jstr(n)); jpush(e, "nodes", jnew(J_OBJ)); jpush(e, "relations", jnew(J_OBJ));
  jpush(e, "updatedAt", jnum(now_ms())); jpush(e, "revision", jstr(uuid()));
  ent_add(K_DIAGRAM, e);
  if (newNoteCtx >= 0) { J *c = ent(K_CONTEXT, rid(newNoteCtx)), *a = ga(c, "items"); if (a) { jpush(a, NULL, refobj("diagram", gsd(e, "id"))); stamp(c); } }
  db_save(); dmode = 0;
  push(V_DIAGRAM, ref(gsd(e, "id")), 0, 0, NULL);
}
static int curDia = -1, curNode = -1, curRel = -1;
static void on_rename_dia(const char *t) {
  char buf[400]; char *n; J *e = ent(K_DIAGRAM, rid(curDia));
  snprintf(buf, sizeof(buf), "%s", t); n = trim(buf);
  if (!e || !*n || !strcmp(n, gsd(e, "name"))) return;
  jset(e, "name", jstr(n)); dia_changed(e); draw(1);
}
static void on_del_dia(void) {
  J *e = ent(K_DIAGRAM, rid(curDia)); char id[200]; int i;
  if (!e) return;
  snprintf(id, sizeof(id), "%s", gsd(e, "id"));
  ent_del(e);
  for (i = 0; i < db.n; i++) if (db.f[i].kind == K_CONTEXT && db.f[i].e && ctx_remove_ref(db.f[i].e, "diagram", id)) stamp(db.f[i].e);
  db_save(); POP(); POP(); draw(1);
}
static void on_node_new(const char *t) {                 /* el text: ara toca on va */
  snprintf(dText, sizeof(dText), "%s", t); dmode = 1; dDia = curDia; draw(1);
}
static void on_node_text(const char *t) {
  J *e = ent(K_DIAGRAM, rid(curDia)), *nd = jget(dia_nodes(e), rid(curNode));
  if (!nd || !strcmp(gsd(nd, "text"), t)) return;
  jset(nd, "text", jstr(t)); dia_changed(e); draw(1);
}
static void on_node_del(void) {                          /* com removeNodes: fora el pòsit i les línies que hi toquen */
  J *e = ent(K_DIAGRAM, rid(curDia)), *rels = dia_rels(e); char id[200]; int i;
  if (!e || !jget(dia_nodes(e), rid(curNode))) return;
  snprintf(id, sizeof(id), "%s", rid(curNode));
  jdel(dia_nodes(e), id);
  for (i = 0; rels && i < rels->n; i++) if (!strcmp(gsd(rels->v[i], "from"), id) || !strcmp(gsd(rels->v[i], "to"), id)) { jdel(rels, rels->k[i]); i--; }
  dia_changed(e); POP(); draw(1);
}
static void on_rel_label(const char *t) {
  J *e = ent(K_DIAGRAM, rid(curDia)), *r = jget(dia_rels(e), rid(curRel));
  if (!r || !strcmp(gsd(r, "label"), t)) return;
  jset(r, "label", jstr(t)); dia_changed(e); draw(1);
}
static void on_rel_del(void) {
  J *e = ent(K_DIAGRAM, rid(curDia));
  if (!e || !jget(dia_rels(e), rid(curRel))) return;
  jdel(dia_rels(e), rid(curRel)); dia_changed(e); POP(); draw(1);
}
static int addBox;
static void on_add_line(const char *t) {
  J *e = ent(K_NOTE, rid(curNote)), *a = ga(e, "content");
  if (!a) return;
  jpush(a, NULL, new_line(addBox, t)); note_changed(e); draw(1);
}
static void on_edit_line(const char *t) {
  J *e = ent(K_NOTE, rid(curNote)); int k;
  if (!e) return;
  flatten(e);
  if ((k = fl_find(rid(curLine))) < 0 || !strcmp(gsd(fl[k].line, "text"), t)) return;
  jset(fl[k].line, "text", jstr(t)); note_changed(e); draw(1);
}
static int lineWhere;                                    /* 0 = a sota, 1 = subcasella */
static void on_new_line(const char *t) {
  J *e = ent(K_NOTE, rid(curNote)), *nl; int k;
  if (!e) return;
  flatten(e);
  if ((k = fl_find(rid(curLine))) < 0) return;
  if (lineWhere == 1) { J *ch = ga(fl[k].line, "children"); if (!ch) return; nl = new_line(1, t); jpush(ch, NULL, nl); }
  else { nl = new_line(!strcmp(gsd(fl[k].line, "type"), "checkbox"), t); jins(fl[k].arr, fl[k].idx + 1, nl); }
  note_changed(e);
  curLine = ref(gsd(nl, "id"));
  POP(); draw(1);
}
static void on_del_line(void) {
  J *e = ent(K_NOTE, rid(curNote)); int k;
  if (!e) return;
  flatten(e);
  if ((k = fl_find(rid(curLine))) < 0) return;
  jfree(jtake(fl[k].arr, fl[k].idx)); note_changed(e); POP(); draw(1);
}
static void on_ev_title(const char *t) {
  char buf[400]; char *n; J *ev = ent(K_EVENT, rid(curEvent));
  snprintf(buf, sizeof(buf), "%s", t); n = trim(buf);
  if (!ev || !*n) return;
  jset(ev, "title", jstr(n)); stamp(ev); db_save(); draw(1);
}
static void on_new_event(const char *t) {
  char buf[400], ds[11]; char *n; J *ev;
  snprintf(buf, sizeof(buf), "%s", t); n = trim(buf);
  if (!*n) return;
  dstr(curDay, ds);
  ev = jnew(J_OBJ); jpush(ev, "id", jstr(uuid())); jpush(ev, "day", jstr(ds)); jpush(ev, "title", jstr(n)); jpush(ev, "updatedAt", jnum(now_ms())); jpush(ev, "revision", jstr(uuid()));
  ent_add(K_EVENT, ev); db_save(); draw(1);
}
/* «9:30», «930», «9.30» o «9» → «09:30»; buit = tot el dia */
static void on_ev_time(const char *t) {
  J *ev = ent(K_EVENT, rid(curEvent)); char buf[40], o[8]; int h = -1, m = 0; char *p;
  if (!ev) return;
  snprintf(buf, sizeof(buf), "%s", t); p = trim(buf);
  if (!*p) { if (!gs(ev, "time")) return; jdel(ev, "time"); stamp(ev); db_save(); draw(1); return; }
  if (strchr(p, ':') || strchr(p, '.') || strchr(p, 'h')) { if (sscanf(p, "%d%*[:.h]%d", &h, &m) < 1) h = -1; }
  else if (strlen(p) <= 2) h = atoi(p); else if (strlen(p) <= 4) { h = atoi(p) / 100; m = atoi(p) % 100; }
  snprintf(o, sizeof(o), "%02d:%02d", h < 0 ? 0 : h, m);
  if (h < 0 || h > 23 || m < 0 || m > 59 || !valid_time(o)) { say("Escriu l'hora com 9:30 o 21:00."); return; }
  { J *v = jget(ev, "time"); if (v) jset(ev, "time", jstr(o)); else {               /* la web la posa entre day i title */
      int i; for (i = 0; i < ev->n && strcmp(ev->k[i], "day"); i++) ;
      jpush(ev, "time", jstr(o));
      if (i < ev->n - 1) { int k; J *tv = ev->v[ev->n - 1]; char *tk = ev->k[ev->n - 1]; for (k = ev->n - 1; k > i + 1; k--) { ev->v[k] = ev->v[k - 1]; ev->k[k] = ev->k[k - 1]; } ev->v[i + 1] = tv; ev->k[i + 1] = tk; } } }
  stamp(ev); db_save(); draw(1);
}
/* «25/12/2026», «25/12» o «2026-12-25» */
static void on_ev_day(const char *t) {
  J *ev = ent(K_EVENT, rid(curEvent)); int d = 0, m = 0, y = 0; long n; char ds[11];
  if (!ev) return;
  if (sscanf(t, "%d-%d-%d", &y, &m, &d) == 3 && y > 31) ;
  else { int k = sscanf(t, "%d/%d/%d", &d, &m, &y); if (k == 2) { int yy, mm, dd; dcivil(today_n(), &yy, &mm, &dd); y = yy; } else if (k != 3) y = 0; if (y > 0 && y < 100) y += 2000; }
  if (y < 1 || m < 1 || m > 12 || d < 1 || d > days_in_month(y, m - 1)) { say("Escriu el dia com 25/12/2026."); return; }
  n = dnum(y, m, d); dstr(n, ds);
  jset(ev, "day", jstr(ds)); stamp(ev); db_save(); draw(1);
}
static void on_del_event(void) { J *ev = ent(K_EVENT, rid(curEvent)); if (!ev) return; ent_del(ev); db_save(); POP(); draw(1); }
static void on_new_rout(const char *t) {
  char buf[400]; char *n; J *r;
  snprintf(buf, sizeof(buf), "%s", t); n = trim(buf);
  if (!*n) return;
  r = jnew(J_OBJ); jpush(r, "id", jstr(uuid())); jpush(r, "name", jstr(n)); jpush(r, "days", jnew(J_ARR)); jpush(r, "updatedAt", jnum(now_ms())); jpush(r, "revision", jstr(uuid()));
  ent_add(K_ROUTINE, r); db_save(); draw(1);
}
static void on_rename_rout(const char *t) {
  char buf[400]; char *n; J *r = ent(K_ROUTINE, rid(curRoutine));
  snprintf(buf, sizeof(buf), "%s", t); n = trim(buf);
  if (!r || !*n || !strcmp(n, gsd(r, "name"))) return;
  jset(r, "name", jstr(n)); stamp(r); db_save(); draw(1);
}
static void on_goal(const char *t) {
  J *r = ent(K_ROUTINE, rid(curRoutine)); char buf[20]; char *p; int g;
  if (!r) return;
  snprintf(buf, sizeof(buf), "%s", t); p = trim(buf);
  if (!*p) { if (!jget(r, "weeklyGoal")) return; jdel(r, "weeklyGoal"); stamp(r); db_save(); draw(1); return; }
  g = atoi(p);
  if (g < 1 || g > 7) { say("L'objectiu és un nombre de dies de l'1 al 7."); return; }
  if (jget(r, "weeklyGoal")) jset(r, "weeklyGoal", jnum(g));
  else {                                                 /* la web el posa just després de days */
    int i, k; jpush(r, "weeklyGoal", jnum(g));
    for (i = 0; i < r->n && strcmp(r->k[i], "days"); i++) ;
    if (i < r->n - 1) { J *tv = r->v[r->n - 1]; char *tk = r->k[r->n - 1]; for (k = r->n - 1; k > i + 1; k--) { r->v[k] = r->v[k - 1]; r->k[k] = r->k[k - 1]; } r->v[i + 1] = tv; r->k[i + 1] = tk; }
  }
  stamp(r); db_save(); draw(1);
}
static void on_del_rout(void) { J *r = ent(K_ROUTINE, rid(curRoutine)); if (!r) return; ent_del(r); db_save(); POP(); draw(1); }

/* ═══════════════════════════ widget, icona i connexions amb el sistema ═══════════════════════════ */
static void w_today(int x, int y, int w, int h) {
  char lab[80], val[200]; long t = today_n(); int i, done = 0; char ds[11];
  db_load(); collect_evs(t); collect_routs(); dstr(t, ds);
  for (i = 0; i < nrouts; i++) done += rout_has(routs[i], ds);
  if (nrouts) snprintf(lab, sizeof(lab), "ElNotas · %d de %d rutines", done, nrouts); else snprintf(lab, sizeof(lab), "ElNotas · avui");
  if (nevs) {                                            /* el proper amb hora; si ja han passat tots, el primer del dia */
    char tt[160], hh[8]; time_t tn = time(NULL); struct tm *tm = localtime(&tn); J *ev = evs[0];
    snprintf(hh, sizeof(hh), "%02d:%02d", tm->tm_hour, tm->tm_min);
    for (i = 0; i < nevs; i++) if (gs(evs[i], "time") && strcmp(gs(evs[i], "time"), hh) >= 0) { ev = evs[i]; break; }
    md_plain(gsd(ev, "title"), tt, sizeof(tt));
    snprintf(val, sizeof(val), "%s%s%s", gs(ev, "time") ? gs(ev, "time") : "", gs(ev, "time") ? " " : "", tt);
  }
  else snprintf(val, sizeof(val), "Cap esdeveniment");
  ui_lv(x, y, w, h, lab, val);
}
static const Widget WG[] = { { "avui", "ElNotas: avui", 2, 1, w_today } };
static void mod_icon(int x, int y, int s) { ic_path(IC_ELNOTAS, x, y, s, 1.8, ICON_FG, ICON_BG); }
static void mod_draw(View *v) {
  db_load();
  switch (v->type) {
    case V_HOME: v_home(v); break;
    case V_CTX: v_ctx(v); break;
    case V_NOTE: v_note(v); break;
    case V_LINE: v_line(v); break;
    case V_NOTEMENU: v_notemenu(v); break;
    case V_NOTECTX: v_notectx(v); break;
    case V_DIAGRAM: v_diagram(v); break;
    case V_DAY: v_day(v); break;
    case V_EVENT: v_event(v); break;
    case V_ROUTINE: v_routine(v); break;
    case V_DATA: v_data(v); break;
    case V_CTXMENU: v_ctxmenu(v); break;
    case V_NODE: v_node(v); break;
    case V_REL: v_rel(v); break;
    case V_DIAMENU: v_diamenu(v); break;
  }
}
static void line_op(View *v, int a) {
  J *e = ent(K_NOTE, rid(v->a)), *l; int k, i;
  if (!e) return;
  flatten(e);
  if ((k = fl_find(rid(v->b))) < 0) return;
  l = fl[k].line; curNote = v->a; curLine = v->b;
  switch (a) {
    case A_L_EDIT: ask("Text de la línia", gsd(l, "text"), on_edit_line); return;
    case A_L_BELOW: lineWhere = 0; ask(!strcmp(gsd(l, "type"), "checkbox") ? "Casella nova" : "Text nou", "", on_new_line); return;
    case A_L_CHILD: lineWhere = 1; ask("Subcasella nova", "", on_new_line); return;
    case A_L_CONVERT:
      if (fl[k].parent) return;
      if (!strcmp(gsd(l, "type"), "text")) { jset(l, "type", jstr("checkbox")); jpush(l, "checked", jbool(0)); jpush(l, "children", jnew(J_ARR)); }
      else { if (ga(l, "children") && ga(l, "children")->n) { say("Primer treu-ne les subcaselles."); return; } jset(l, "type", jstr("text")); jdel(l, "checked"); jdel(l, "children"); }
      note_changed(e); draw(1); return;
    case A_L_UP: case A_L_DOWN: {
      int j = fl[k].idx + (a == A_L_UP ? -1 : 1); J *arr = fl[k].arr, *tmp;
      if (j < 0 || j >= arr->n) return;
      tmp = arr->v[j]; arr->v[j] = arr->v[fl[k].idx]; arr->v[fl[k].idx] = tmp;
      note_changed(e); draw(0); return;
    }
    case A_L_IN: {                                       /* passa a ser l'última subcasella de la casella de dalt */
      J *prev = fl[k].idx > 0 ? fl[k].arr->v[fl[k].idx - 1] : NULL, *ch = prev ? ga(prev, "children") : NULL;
      if (!ch || strcmp(gsd(prev, "type"), "checkbox")) { say("Cal una casella just a sobre, al mateix nivell."); return; }
      jpush(ch, NULL, jtake(fl[k].arr, fl[k].idx)); note_changed(e); draw(0); return;
    }
    case A_L_OUT: {                                      /* surt de la casella pare i queda just després */
      int p = fl_of(fl[k].parent);
      if (p < 0) return;
      { J *mv = jtake(fl[k].arr, fl[k].idx); jins(fl[p].arr, fl[p].idx + 1, mv); }
      note_changed(e); draw(0); return;
    }
    case A_L_DEL: {
      J *ch = ga(l, "children");
      if (ch && ch->n) { confirm("Esborra", "S'esborrarà la casella amb totes les subcaselles.", "Esborra", on_del_line); return; }
      jfree(jtake(fl[k].arr, fl[k].idx)); note_changed(e); POP(); draw(1); return;
    }
  }
  (void)i;
}
static void mod_action(View *v, int a, int arg) {
  db_load();
  switch (a) {
    case A_TAB: v->sel = arg; v->page = 0; draw(0); break;
    case A_DATA: push(V_DATA, 0, 0, 0, NULL); break;
    case A_OPENCTX: push(V_CTX, arg, 0, 0, NULL); break;
    case A_NEWCTX: newCtxNote = v->type == V_NOTECTX ? arg : -1; newCtxKind = v->type == V_NOTECTX ? v->b : 0; ask("Nom del context", "", on_new_ctx); break;
    case A_CTXMENU: push(V_CTXMENU, arg, 0, 0, NULL); break;
    case A_C_RENAME: curCtx = arg; ask("Nom del context", gsd(ent(K_CONTEXT, rid(arg)), "name"), on_rename_ctx); break;
    case A_C_DEL: { static char m[300]; curCtx = arg; snprintf(m, sizeof(m), "S'esborrarà el context «%s». Les notes no s'esborren.", gsd(ent(K_CONTEXT, rid(arg)), "name")); confirm("Esborra el context", m, "Esborra", on_del_ctx); break; }
    case A_OPENITEM: dmode = 0; push(arg & 1 ? V_DIAGRAM : V_NOTE, arg >> 1, 0, 0, NULL); break;
    case A_NEWNOTE: newNoteCtx = arg; ask("Nom de la nota", "", on_new_note); break;
    case A_TOGGLE: {
      J *e = ent(K_NOTE, rid(v->a)); int k;
      if (!e) break;
      flatten(e);
      if ((k = fl_find(rid(arg))) < 0) break;
      jset(fl[k].line, "checked", jbool(!gb(fl[k].line, "checked"))); note_changed(e); draw(0); break;
    }
    case A_LINE: push(V_LINE, v->a, arg, 0, NULL); break;
    case A_ADDBOX: case A_ADDTEXT: curNote = arg; addBox = a == A_ADDBOX; ask(addBox ? "Casella nova" : "Text nou", "", on_add_line); break;
    case A_L_EDIT: case A_L_BELOW: case A_L_CHILD: case A_L_CONVERT: case A_L_UP: case A_L_DOWN: case A_L_IN: case A_L_OUT: case A_L_DEL: line_op(v, a); break;
    case A_L_LINK: dmode = 0; push(arg & 1 ? V_DIAGRAM : V_NOTE, arg >> 1, 0, 0, NULL); break;
    case A_NOTEMENU: push(V_NOTEMENU, arg, 0, 0, NULL); break;
    case A_N_RENAME: curNote = arg; ask("Nom de la nota", gsd(ent(K_NOTE, rid(arg)), "name"), on_rename_note); break;
    case A_N_DEL: { static char m[300]; curNote = arg; snprintf(m, sizeof(m), "S'esborrarà la nota «%s» i es traurà dels seus contextos.", gsd(ent(K_NOTE, rid(arg)), "name")); confirm("Esborra la nota", m, "Esborra", on_del_note); break; }
    case A_N_CTX: push(V_NOTECTX, arg, 0, 0, NULL); break;
    case A_CTXTOGGLE: {
      J *c = ent(K_CONTEXT, rid(arg)); const char *id = rid(v->a);
      const char *kind = v->b ? "diagram" : "note";
      if (!c || !ga(c, "items")) break;
      if (ctx_has(c, kind, id)) ctx_remove_ref(c, kind, id); else jpush(ga(c, "items"), NULL, refobj(kind, id));
      stamp(c); db_save(); draw(0); break;
    }
    case A_MONTH: { int y, m, d; dcivil(calMonth, &y, &m, &d); m += arg; if (m < 1) { m = 12; y--; } if (m > 12) { m = 1; y++; } calMonth = dnum(y, m, 1); draw(0); break; }
    case A_TODAY: if (arg) weekStart = NODAY; else calMonth = NODAY; draw(0); break;
    case A_WEEK: weekStart += 7 * arg; v->page = 0; draw(0); break;
    case A_DAY: push(V_DAY, 0, (int)(calMonth + arg), 0, NULL); break;
    case A_DAYSTEP: v->b += arg; v->page = 0; draw(0); break;
    case A_NEWEVENT: curDay = v->b; ask("Títol de l'esdeveniment", "", on_new_event); break;
    case A_EVENT: push(V_EVENT, arg, 0, 0, NULL); break;
    case A_E_TITLE: curEvent = v->a; ask("Títol de l'esdeveniment", gsd(ent(K_EVENT, rid(v->a)), "title"), on_ev_title); break;
    case A_E_TIME: curEvent = v->a; ask("Hora (p. ex. 9:30)", gsd(ent(K_EVENT, rid(v->a)), "time"), on_ev_time); break;
    case A_E_NOTIME: { J *ev = ent(K_EVENT, rid(v->a)); if (!ev || !jget(ev, "time")) break; jdel(ev, "time"); stamp(ev); db_save(); draw(0); break; }
    case A_R_NOGOAL: { J *r = ent(K_ROUTINE, rid(v->a)); if (!r || !jget(r, "weeklyGoal")) break; jdel(r, "weeklyGoal"); stamp(r); db_save(); draw(0); break; }
    case A_E_DAY: {
      static char init[16]; int y, m, d; curEvent = v->a; dcivil(dparse(gs(ent(K_EVENT, rid(v->a)), "day")), &y, &m, &d);
      snprintf(init, sizeof(init), "%d/%d/%d", d, m, y); ask("Dia (dd/mm/aaaa)", init, on_ev_day); break;
    }
    case A_E_DEL: curEvent = v->a; confirm("Esborra l'esdeveniment", "S'esborrarà aquest esdeveniment.", "Esborra", on_del_event); break;
    case A_RTOGGLE: {
      J *r = ent(K_ROUTINE, rid(arg / 8)); int k = arg % 8; long n = k == 7 ? (long)v->b : weekStart + k; char ds[11];
      if (!r) break;
      dstr(n, ds);
      if (!rout_has(r, ds) && n > today_n()) { say("Les rutines no es poden marcar en dies que encara no han arribat."); break; }
      rout_set(r, ds, !rout_has(r, ds)); draw(0); break;
    }
    case A_NEWROUT: ask("Nom de la rutina", "", on_new_rout); break;
    case A_ROUT: push(V_ROUTINE, arg, 0, 0, NULL); break;
    case A_R_RENAME: curRoutine = v->a; ask("Nom de la rutina", gsd(ent(K_ROUTINE, rid(v->a)), "name"), on_rename_rout); break;
    case A_R_GOAL: {
      static char init[8]; J *r = ent(K_ROUTINE, rid(v->a)); curRoutine = v->a;
      if (jget(r, "weeklyGoal")) snprintf(init, sizeof(init), "%d", (int)gn(r, "weeklyGoal", 0)); else init[0] = 0;
      ask("Dies a la setmana (de l'1 al 7)", init, on_goal); break;
    }
    case A_R_DEL: { static char m[300]; curRoutine = v->a; snprintf(m, sizeof(m), "S'esborrarà la rutina «%s» amb tots els dies marcats.", gsd(ent(K_ROUTINE, rid(v->a)), "name")); confirm("Esborra la rutina", m, "Esborra", on_del_rout); break; }
    case A_EXPORT: do_export(); break;
    case A_IMPORT: {
      static char m[400];
      if (arg < 0 || arg >= nbk) break;
      snprintf(impName, sizeof(impName), "%s", bkNames[arg]);
      snprintf(m, sizeof(m), "%s les notes del lector se substituiran per les de «%s».", changed ? "Tens canvis sense exportar que es perdran:" : "Totes", impName);
      confirm("Importa la còpia", m, "Importa", do_import); break;
    }
    case A_ZOOM: v->sel = !v->sel; v->page = 0; draw(1); break;
    case A_NEWDIA: newNoteCtx = arg; ask("Nom del diagrama", "", on_new_dia); break;
    case A_D_ADD: curDia = v->a; ask("Text del pòsit", "", on_node_new); break;
    case A_D_CANCEL: dmode = 0; draw(0); break;
    case A_D_MENU: push(V_DIAMENU, v->a, 0, 0, NULL); break;
    case A_D_CELL: {                                     /* la casella tocada → posició al diagrama */
      J *e = ent(K_DIAGRAM, rid(v->a)), *nodes = dia_nodes(e); int c = arg % vCols, r = arg / vCols;
      long long px = (long long)floor(vMinx + (vAx + c * vCell + vCell / 2 - vOx) / vS + 0.5), py = (long long)floor(vMiny + (vAy + r * vCell + vCell / 2 - vOy) / vS + 0.5);
      if (!nodes) break;
      if (dmode == 1) {
        J *nd = jnew(J_OBJ); const char *nid = uuid();
        jpush(nd, "id", jstr(nid)); jpush(nd, "text", jstr(dText)); jpush(nd, "positionX", jnum(px)); jpush(nd, "positionY", jnum(py)); jpush(nd, "done", jbool(0));
        jpush(nodes, nid, nd);
      } else if (dmode == 2) {
        J *nd = jget(nodes, rid(dNode));
        if (nd) { jset(nd, "positionX", jnum(px)); jset(nd, "positionY", jnum(py)); }
      }
      dmode = 0; dia_changed(e); draw(0); break;
    }
    case A_D_NODE:
      if (dmode == 3) {                                  /* uneix dNode amb aquest, amb fletxa, com la web */
        J *e = ent(K_DIAGRAM, rid(v->a)), *rels = dia_rels(e), *r; const char *rid2;
        if (arg == dNode) { say("Toca un altre pòsit."); break; }
        if (!rels) break;
        r = jnew(J_OBJ); rid2 = uuid();
        jpush(r, "id", jstr(rid2)); jpush(r, "from", jstr(rid(dNode))); jpush(r, "to", jstr(rid(arg))); jpush(r, "directed", jbool(1)); jpush(r, "label", jstr(""));
        jpush(rels, rid2, r);
        dmode = 0; dia_changed(e); draw(0); break;
      }
      push(V_NODE, v->a, arg, 0, NULL); break;
    case A_P_TEXT: curDia = v->a; curNode = v->b; ask("Text del pòsit", gsd(jget(dia_nodes(ent(K_DIAGRAM, rid(v->a))), rid(v->b)), "text"), on_node_text); break;
    case A_P_DONE: { J *e = ent(K_DIAGRAM, rid(v->a)), *nd = jget(dia_nodes(e), rid(v->b)); if (!nd) break; jset(nd, "done", jbool(!gb(nd, "done"))); dia_changed(e); draw(0); break; }
    case A_P_MOVE: case A_P_LINK: dmode = a == A_P_MOVE ? 2 : 3; dNode = v->b; dDia = v->a; POP(); draw(1); break;
    case A_P_DEL: curDia = v->a; curNode = v->b; confirm("Esborra el pòsit", "S'esborrarà el pòsit i les línies que hi arriben.", "Esborra", on_node_del); break;
    case A_P_REL: push(V_REL, v->a, arg, 0, NULL); break;
    case A_R2_LABEL: curDia = v->a; curRel = v->b; ask("Etiqueta de la línia", gsd(jget(dia_rels(ent(K_DIAGRAM, rid(v->a))), rid(v->b)), "label"), on_rel_label); break;
    case A_R2_DIR: case A_R2_SWAP: {
      J *e = ent(K_DIAGRAM, rid(v->a)), *r = jget(dia_rels(e), rid(v->b));
      if (!r) break;
      if (a == A_R2_DIR) jset(r, "directed", jbool(!gb(r, "directed")));
      else { char f[200]; snprintf(f, sizeof(f), "%s", gsd(r, "from")); jset(r, "from", jstr(gsd(r, "to"))); jset(r, "to", jstr(f)); }
      dia_changed(e); draw(0); break;
    }
    case A_R2_DEL: curDia = v->a; curRel = v->b; confirm("Esborra la línia", "S'esborrarà aquesta línia entre els dos pòsits.", "Esborra", on_rel_del); break;
    case A_DM_RENAME: curDia = v->a; ask("Nom del diagrama", gsd(ent(K_DIAGRAM, rid(v->a)), "name"), on_rename_dia); break;
    case A_DM_CTX: push(V_NOTECTX, v->a, 1, 0, NULL); break;
    case A_DM_DEL: { static char m[300]; curDia = v->a; snprintf(m, sizeof(m), "S'esborrarà el diagrama «%s» i es traurà dels seus contextos.", gsd(ent(K_DIAGRAM, rid(v->a)), "name")); confirm("Esborra el diagrama", m, "Esborra", on_del_dia); break; }
  }
}
static void mod_open(View *v) { v->sel = TAB_NOTES; v->page = 0; mkdir(FOLDER, 0777); db_load(); }
__attribute__((visibility("default"))) void escriptori_resume(char *buf, int n) { snprintf(buf, (size_t)n, "%s", lastTitle); }
static Module M = { ESC_API_MIN, "elnotas", "ElNotas", 0, mod_icon, mod_draw, mod_action, NULL, mod_open, 0, NULL, 1, WG };
__attribute__((visibility("default"))) Module *escriptori_module(const Host *h) { H = h; return &M; }
