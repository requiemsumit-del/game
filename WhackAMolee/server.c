/*
 * Whack a Molee - game server written in C
 * The browser shows HTML + CSS; all game logic runs here. No JavaScript.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
  #include <winsock2.h>
  #include <windows.h>
  typedef SOCKET sock_t;
  typedef int socklen_type;
  #define CLOSESOCK closesocket
  #define BAD_SOCK INVALID_SOCKET
#else
  #include <sys/socket.h>
  #include <sys/select.h>
  #include <netinet/in.h>
  #include <arpa/inet.h>
  #include <unistd.h>
  #include <signal.h>
  typedef int sock_t;
  typedef socklen_t socklen_type;
  #define CLOSESOCK close
  #define BAD_SOCK (-1)
#endif

#define DEFAULT_PORT 8080
#define HOLES        9
#define GAME_MS      30000LL
#define GRACE_MS     400LL      /* allowance for a click made just as the mole moves */
#define MAX_ROUNDS   30
#define MAX_CLIENTS  16
#define PAGE_SIZE    16384
#define SCORE_FILE   "highscore.txt"

typedef struct {
    int active;                 /* 1 once a game has been started        */
    int id;                     /* changes every game, rejects old links */
    int level;                  /* 1 easy, 2 normal, 3 hard              */
    int interval;               /* seconds each mole stays up            */
    long long start;            /* start time in milliseconds            */
    int hole[MAX_ROUNDS];       /* mole position for every round         */
    int whacked[MAX_ROUNDS];    /* 1 if that mole was already hit        */
    int hits, misses;
} Game;

static Game game;
static int best = 0;

/* ---------- helpers ---------- */

static long long now_ms(void)
{
#ifdef _WIN32
    return (long long)GetTickCount64();
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
#endif
}

static void load_best(void)
{
    FILE *f = fopen(SCORE_FILE, "r");
    if (!f) return;
    if (fscanf(f, "%d", &best) != 1) best = 0;
    fclose(f);
}

static void save_best(void)
{
    FILE *f = fopen(SCORE_FILE, "w");
    if (!f) return;
    fprintf(f, "%d\n", best);
    fclose(f);
}

/* Read a whole text file into memory. Caller frees it. */
static char *read_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    long n;
    char *buf;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    rewind(f);
    buf = malloc((size_t)n + 1);
    if (buf) {
        size_t got = fread(buf, 1, (size_t)n, f);
        buf[got] = '\0';
    }
    fclose(f);
    return buf;
}

/* Append text to a fixed-size buffer without overflowing it. */
static void append(char *dst, size_t size, const char *src, size_t len)
{
    size_t used = strlen(dst);
    if (used + len >= size) len = size - used - 1;
    memcpy(dst + used, src, len);
    dst[used + len] = '\0';
}

/* Copy an HTML template, replacing every {{KEY}} with its value. */
static void render(const char *tpl, const char *keys[], const char *vals[],
                   int count, char *out, size_t size)
{
    out[0] = '\0';
    while (*tpl) {
        int i, found = 0;
        if (tpl[0] == '{' && tpl[1] == '{') {
            for (i = 0; i < count; i++) {
                size_t k = strlen(keys[i]);
                if (strncmp(tpl + 2, keys[i], k) == 0 &&
                    strncmp(tpl + 2 + k, "}}", 2) == 0) {
                    append(out, size, vals[i], strlen(vals[i]));
                    tpl += k + 4;
                    found = 1;
                    break;
                }
            }
        }
        if (!found) append(out, size, tpl++, 1);
    }
}

/* ---------- game logic ---------- */

static void start_game(int level)
{
    int i;
    int next_id = game.id + 1;

    memset(&game, 0, sizeof game);
    game.id = next_id;
    game.active = 1;
    game.level = level;
    game.interval = 4 - level;          /* 3 s, 2 s, 1 s */
    game.start = now_ms();

    game.hole[0] = rand() % HOLES;
    for (i = 1; i < MAX_ROUNDS; i++)    /* never the same hole twice in a row */
        game.hole[i] = (game.hole[i - 1] + 1 + rand() % (HOLES - 1)) % HOLES;
}

static void whack(int id, int round, int hole)
{
    long long elapsed, interval_ms;
    int current;

    if (!game.active || id != game.id) return;
    elapsed = now_ms() - game.start;
    if (elapsed >= GAME_MS) return;

    interval_ms = game.interval * 1000LL;
    current = (int)(elapsed / interval_ms);
    if (round < 0 || round >= MAX_ROUNDS) return;
    if (round != current &&
        !(round == current - 1 && elapsed - current * interval_ms < GRACE_MS))
        return;                         /* too late, or a replayed link */

    if (hole == game.hole[round]) {
        if (!game.whacked[round]) {
            game.whacked[round] = 1;
            game.hits++;
        }
    } else {
        game.misses++;
    }
}

/* ---------- pages ---------- */

static void page_start(const char *tpl, char *out)
{
    char b[16];
    const char *keys[] = { "BEST" };
    const char *vals[] = { b };
    snprintf(b, sizeof b, "%d", best);
    render(tpl, keys, vals, 1, out, PAGE_SIZE);
}

static void page_game(const char *tpl, long long elapsed, char *out)
{
    long long interval_ms = game.interval * 1000LL;
    int round = (int)(elapsed / interval_ms);
    long long next = (round + 1) * interval_ms;
    long long age = elapsed - round * interval_ms;
    char board[4096] = "";
    char refresh[24], score[24], left[24], misses[24], gone[24], level[24];
    const char *names[] = { "Easy", "Normal", "Hard" };
    const char *keys[] = { "REFRESH", "SCORE", "TIME", "MISSES",
                           "ELAPSED", "LEVEL", "BOARD" };
    const char *vals[] = { refresh, score, left, misses, gone, level, board };
    int i;

    if (next > GAME_MS) next = GAME_MS;

    for (i = 0; i < HOLES; i++) {
        char cell[512], mole[256] = "";
        if (i == game.hole[round]) {
            int hit = game.whacked[round];
            snprintf(mole, sizeof mole,
                "<span class=\"mole%s\" style=\"animation-delay:-%lldms\">"
                "<i class=\"eye l\"></i><i class=\"eye r\"></i><i class=\"nose\"></i>"
                "</span>%s",
                hit ? " hit" : "", hit ? 0 : age,
                hit ? "<b class=\"bonk\">BONK! +10</b>" : "");
        }
        snprintf(cell, sizeof cell,
            "<a class=\"hole\" href=\"/hit?g=%d&amp;r=%d&amp;h=%d\" "
            "aria-label=\"Hole %d\"><span class=\"pit\">%s</span></a>\n",
            game.id, round, i, i + 1, mole);
        append(board, sizeof board, cell, strlen(cell));
    }

    snprintf(refresh, sizeof refresh, "%lld", (next - elapsed + 999) / 1000);
    snprintf(score,   sizeof score,   "%d", game.hits * 10);
    snprintf(left,    sizeof left,    "%lld", (GAME_MS - elapsed + 999) / 1000);
    snprintf(misses,  sizeof misses,  "%d", game.misses);
    snprintf(gone,    sizeof gone,    "%lld", elapsed);
    snprintf(level,   sizeof level,   "%s", names[game.level - 1]);
    render(tpl, keys, vals, 7, out, PAGE_SIZE);
}

static void page_over(const char *tpl, char *out)
{
    char score[16], hits[16], misses[16], top[16], again[16];
    int points = game.hits * 10;
    int clicks = game.hits + game.misses;
    char acc[16];
    const char *keys[] = { "SCORE", "HITS", "MISSES", "ACCURACY", "BEST", "LEVEL" };
    const char *vals[] = { score, hits, misses, acc, top, again };

    if (points > best) { best = points; save_best(); }

    snprintf(score,  sizeof score,  "%d", points);
    snprintf(hits,   sizeof hits,   "%d", game.hits);
    snprintf(misses, sizeof misses, "%d", game.misses);
    snprintf(acc,    sizeof acc,    "%d", clicks ? game.hits * 100 / clicks : 0);
    snprintf(top,    sizeof top,    "%d", best);
    snprintf(again,  sizeof again,  "%d", game.level);
    render(tpl, keys, vals, 6, out, PAGE_SIZE);
}

/* ---------- HTTP ---------- */

static void send_all(sock_t c, const char *data, size_t len)
{
    while (len > 0) {
        int n = send(c, data, (int)len, 0);
        if (n <= 0) return;
        data += n;
        len -= (size_t)n;
    }
}

static void respond(sock_t c, const char *status, const char *type,
                    const char *extra, const char *body)
{
    char head[512];
    snprintf(head, sizeof head,
             "HTTP/1.1 %s\r\nContent-Type: %s; charset=utf-8\r\n"
             "Content-Length: %zu\r\nCache-Control: no-store\r\n"
             "Connection: close\r\n%s\r\n",
             status, type, strlen(body), extra);
    send_all(c, head, strlen(head));
    send_all(c, body, strlen(body));
}

static void redirect_home(sock_t c)
{
    respond(c, "303 See Other", "text/plain", "Location: /\r\n", "");
}

static void show_screen(sock_t c)
{
    static char out[PAGE_SIZE];
    long long elapsed = game.active ? now_ms() - game.start : 0;
    const char *path = !game.active      ? "web/start.html"
                     : elapsed < GAME_MS ? "web/game.html"
                     :                     "web/over.html";
    char *tpl = read_file(path);

    if (!tpl) {
        respond(c, "500 Internal Server Error", "text/plain", "",
                "Missing web files. Run the program from the project folder.");
        return;
    }
    if (!game.active)           page_start(tpl, out);
    else if (elapsed < GAME_MS) page_game(tpl, elapsed, out);
    else                        page_over(tpl, out);
    respond(c, "200 OK", "text/html", "", out);
    free(tpl);
}

static void handle(sock_t c)
{
    char req[4096], path[256];
    int level, id, round, hole;
    int n = recv(c, req, sizeof req - 1, 0);

    if (n <= 0) return;
    req[n] = '\0';
    if (sscanf(req, "GET %255s", path) != 1) return;

    if (strcmp(path, "/") == 0) {
        show_screen(c);
    } else if (strcmp(path, "/style.css") == 0) {
        char *css = read_file("web/style.css");
        respond(c, css ? "200 OK" : "404 Not Found", "text/css", "", css ? css : "");
        free(css);
    } else if (sscanf(path, "/start?level=%d", &level) == 1 && level >= 1 && level <= 3) {
        start_game(level);
        redirect_home(c);
    } else if (sscanf(path, "/hit?g=%d&r=%d&h=%d", &id, &round, &hole) == 3) {
        whack(id, round, hole);
        redirect_home(c);
    } else if (strcmp(path, "/menu") == 0) {
        game.active = 0;
        redirect_home(c);
    } else {
        respond(c, "404 Not Found", "text/plain", "", "Not found");
    }
}

int main(int argc, char **argv)
{
    int port = argc > 1 ? atoi(argv[1]) : DEFAULT_PORT;
    sock_t server, client[MAX_CLIENTS];
    struct sockaddr_in addr;
    int i, yes = 1;

    if (port <= 0 || port > 65535) port = DEFAULT_PORT;
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 1;
#else
    signal(SIGPIPE, SIG_IGN);
#endif
    srand((unsigned)time(NULL));
    load_best();

    server = socket(AF_INET, SOCK_STREAM, 0);
    if (server == BAD_SOCK) { puts("Could not create socket."); return 1; }
#ifndef _WIN32
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
#else
    (void)yes;
#endif
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);   /* this computer only */

    if (bind(server, (struct sockaddr *)&addr, sizeof addr) != 0 ||
        listen(server, MAX_CLIENTS) != 0) {
        printf("Port %d is busy. Try: whack 9090\n", port);
        return 1;
    }
    printf("Whack a Molee is running.\nOpen http://localhost:%d in your browser."
           "\nPress Ctrl+C to stop.\n", port);
    fflush(stdout);

    for (i = 0; i < MAX_CLIENTS; i++) client[i] = BAD_SOCK;

    /* select() lets idle browser connections wait without blocking others */
    for (;;) {
        fd_set set;
        sock_t top = server;
        FD_ZERO(&set);
        FD_SET(server, &set);
        for (i = 0; i < MAX_CLIENTS; i++)
            if (client[i] != BAD_SOCK) {
                FD_SET(client[i], &set);
                if (client[i] > top) top = client[i];
            }
        if (select((int)top + 1, &set, NULL, NULL, NULL) < 0) continue;

        for (i = 0; i < MAX_CLIENTS; i++)
            if (client[i] != BAD_SOCK && FD_ISSET(client[i], &set)) {
                handle(client[i]);
                CLOSESOCK(client[i]);
                client[i] = BAD_SOCK;
            }

        if (FD_ISSET(server, &set)) {
            struct sockaddr_in peer;
            socklen_type len = sizeof peer;
            sock_t c = accept(server, (struct sockaddr *)&peer, &len);
            if (c == BAD_SOCK) continue;
            for (i = 0; i < MAX_CLIENTS && client[i] != BAD_SOCK; i++) {}
            if (i == MAX_CLIENTS) {     /* full: drop the oldest slot */
                CLOSESOCK(client[0]);
                i = 0;
            }
            client[i] = c;
        }
    }
}
