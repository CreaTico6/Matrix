#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <signal.h>

#ifndef UNLOCK_SEQUENCE
#define UNLOCK_SEQUENCE "neo"
#endif

typedef struct s_app {
    Display *display;
    Window window;
    GC gc;
    XFontStruct *font;
    Cursor blank_cursor;
    Pixmap blank_pixmap;
    int screen;
    int width;
    int height;
    int char_w;
    int char_h;
    int cols;
    
    int num_drops;
    int *drops_x;  
    float *drops_y;
    int *spawn_y;  
    float *speeds;
    int *lengths;
    
    char *recent;
    size_t recent_len;
    unsigned long bg_pixel;
    unsigned long bright_green;
    unsigned long greens[5];
    unsigned long signature_color;
    time_t timeout_seconds;
    char unlock_sequence[64];
    int rotation;
} App;

static volatile sig_atomic_t screen_rotation_active = 0;

static void run_command_best_effort(const char* cmd);

static const char *rotation_mode_name(int rotation) {
    switch (rotation) {
        case 1:
            return "right";
        case 2:
            return "inverted";
        case 3:
            return "left";
        default:
            return "normal";
    }
}

static void apply_screen_rotation(int rotation) {
    if (rotation == 0 || getenv("DISPLAY") == NULL) {
        return;
    }

    if (system("command -v xrandr >/dev/null 2>&1") != 0) {
        return;
    }

    char cmd[512];
    snprintf(cmd, sizeof(cmd),
             "for out in $(xrandr --query | awk '/ connected/{print $1}'); do xrandr --output \"$out\" --rotate %s >/dev/null 2>&1; done",
             rotation_mode_name(rotation));
    run_command_best_effort(cmd);
    screen_rotation_active = 1;
}

static void restore_screen_rotation(void) {
    if (!screen_rotation_active) {
        return;
    }

    run_command_best_effort("for out in $(xrandr --query | awk '/ connected/{print $1}'); do xrandr --output \"$out\" --rotate normal >/dev/null 2>&1; done");
    screen_rotation_active = 0;
}

static void run_command_best_effort(const char* cmd) {
    int rc = system(cmd);
    (void)rc;
}

static unsigned long get_color(Display *display, const char *color_name) {
    XColor color, exact_color;
    Colormap cmap = DefaultColormap(display, DefaultScreen(display));

    if (XAllocNamedColor(display, cmap, color_name, &color, &exact_color)) {
        return color.pixel;
    }
    return BlackPixel(display, DefaultScreen(display));
}

static void strip_newlines(char *text) {
    size_t len = strlen(text);

    while (len > 0 && (text[len - 1] == '\n' || text[len - 1] == '\r')) {
        text[--len] = '\0';
    }
}

static int random_rotation_choice(void) {
    unsigned char value = 0;
    FILE *urandom = fopen("/dev/urandom", "rb");

    if (urandom != NULL) {
        if (fread(&value, 1, 1, urandom) == 1) {
            fclose(urandom);
            return (int)(value % 4);
        }
        fclose(urandom);
    }

    return rand() % 4;
}

static time_t prompt_timeout_seconds(void) {
    const long default_minutes = 66;
    long minutes = default_minutes;

    if (!isatty(STDIN_FILENO)) {
        return (time_t)minutes * 60;
    }

    char line[64];
    printf("Tempo até bloquear (minutos) [66]: ");
    fflush(stdout);

    if (fgets(line, sizeof(line), stdin) != NULL) {
        strip_newlines(line);
        if (line[0] != '\0') {
            char *endptr = NULL;
            long parsed = strtol(line, &endptr, 10);
            if (endptr != NULL && *endptr == '\0' && parsed > 0) {
                minutes = parsed;
            }
        }
    }

    return (time_t)minutes * 60;
}

static void prompt_unlock_sequence(char *buffer, size_t buffer_size) {
    const char *fallback_sequence = UNLOCK_SEQUENCE;

    if (!isatty(STDIN_FILENO)) {
        strncpy(buffer, fallback_sequence, buffer_size - 1);
        buffer[buffer_size - 1] = '\0';
        return;
    }

    printf("Sequência de desbloqueio: ");
    fflush(stdout);

    if (fgets(buffer, buffer_size, stdin) == NULL) {
        strncpy(buffer, fallback_sequence, buffer_size - 1);
        buffer[buffer_size - 1] = '\0';
        return;
    }

    strip_newlines(buffer);
    if (buffer[0] == '\0') {
        strncpy(buffer, fallback_sequence, buffer_size - 1);
        buffer[buffer_size - 1] = '\0';
    }
}

static int prompt_rotation(void) {
    if (!isatty(STDIN_FILENO)) {
        return random_rotation_choice();
    }

    char line[16];
    printf("Rodar ecrã? (n)ormal, (r)ight, (i)nvertido, (l)eft [aleatório]: ");
    fflush(stdout);

    if (fgets(line, sizeof(line), stdin) == NULL) {
        return random_rotation_choice();
    }

    strip_newlines(line);
    if (line[0] == '\0') {
        return random_rotation_choice();
    }
    if (line[0] == 'r' || line[0] == 'R') {
        return 1;
    }
    if (line[0] == 'i' || line[0] == 'I') {
        return 2;
    }
    if (line[0] == 'l' || line[0] == 'L') {
        return 3;
    }

    if (line[0] == 'n' || line[0] == 'N') {
        return 0;
    }

    return random_rotation_choice();
}

static void free_app(App *app) {
    restore_screen_rotation();

    if (app->display != NULL) {
        XUngrabKeyboard(app->display, CurrentTime);
        XUngrabPointer(app->display, CurrentTime);

        if (app->window != None && app->blank_cursor != None) {
            XUndefineCursor(app->display, app->window);
        }
        if (app->blank_cursor != None) {
            XFreeCursor(app->display, app->blank_cursor);
        }
        if (app->blank_pixmap != None) {
            XFreePixmap(app->display, app->blank_pixmap);
        }
        if (app->gc != None) {
            XFreeGC(app->display, app->gc);
        }
        if (app->font != NULL) {
            XFreeFont(app->display, app->font);
        }
        if (app->window != None) {
            XDestroyWindow(app->display, app->window);
        }
        XCloseDisplay(app->display);
    }

    free(app->drops_x);
    free(app->drops_y);
    free(app->spawn_y); 
    free(app->speeds);
    free(app->lengths);
    free(app->recent);
}

static int init_app(App *app, time_t timeout_seconds, const char *unlock_sequence, int rotation) {
    memset(app, 0, sizeof(*app));

    app->timeout_seconds = timeout_seconds;
    snprintf(app->unlock_sequence, sizeof(app->unlock_sequence), "%s", unlock_sequence);
    app->rotation = rotation;

    app->display = XOpenDisplay(NULL);
    if (app->display == NULL) {
        fprintf(stderr, "Erro: não foi possível abrir o display X11.\n");
        return 1;
    }

    app->screen = DefaultScreen(app->display);
    app->width = DisplayWidth(app->display, app->screen);
    app->height = DisplayHeight(app->display, app->screen);

    app->bg_pixel = BlackPixel(app->display, app->screen);
    app->bright_green = get_color(app->display, "pale green");
    app->signature_color = get_color(app->display, "grey12");

    app->greens[0] = get_color(app->display, "green2");
    app->greens[1] = get_color(app->display, "green3");
    app->greens[2] = get_color(app->display, "green4");
    app->greens[3] = 0x004400; 
    app->greens[4] = 0x001800; 

    XSetWindowAttributes attr;
    memset(&attr, 0, sizeof(attr));
    attr.override_redirect = True;
    attr.background_pixel = app->bg_pixel;

    app->window = XCreateWindow(app->display, RootWindow(app->display, app->screen),
        0, 0, (unsigned int)app->width, (unsigned int)app->height, 0,
        CopyFromParent, InputOutput, CopyFromParent,
        CWOverrideRedirect | CWBackPixel, &attr);
    if (app->window == None) {
        fprintf(stderr, "Erro: não foi possível criar a janela de bloqueio.\n");
        return 1;
    }

    XSelectInput(app->display, app->window, KeyPressMask | ExposureMask);
    XMapRaised(app->display, app->window);
    XSetInputFocus(app->display, app->window, RevertToParent, CurrentTime);

    app->gc = XCreateGC(app->display, app->window, 0, NULL);
    if (app->gc == None) {
        fprintf(stderr, "Erro: não foi possível criar o contexto gráfico.\n");
        return 1;
    }

    app->font = XLoadQueryFont(app->display, "15x30");
    if (app->font != NULL) {
        XSetFont(app->display, app->gc, app->font->fid);
    }

    app->blank_pixmap = XCreatePixmap(app->display, app->window, 1, 1, 1);
    if (app->blank_pixmap == None) {
        fprintf(stderr, "Erro: não foi possível criar o cursor invisível.\n");
        return 1;
    }

    XColor dummy;
    memset(&dummy, 0, sizeof(dummy));
    app->blank_cursor = XCreatePixmapCursor(app->display, app->blank_pixmap, app->blank_pixmap,
                                            &dummy, &dummy, 0, 0);
    if (app->blank_cursor == None) {
        fprintf(stderr, "Erro: não foi possível criar o cursor invisível.\n");
        return 1;
    }

    XDefineCursor(app->display, app->window, app->blank_cursor);

    if (XGrabKeyboard(app->display, app->window, True, GrabModeAsync, GrabModeAsync, CurrentTime) != GrabSuccess) {
        fprintf(stderr, "Aviso: não foi possível capturar o teclado.\n");
    }
    if (XGrabPointer(app->display, app->window, False,
                     ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
                     GrabModeAsync, GrabModeAsync, None, app->blank_cursor, CurrentTime) != GrabSuccess) {
        fprintf(stderr, "Aviso: não foi possível capturar o rato.\n");
    }

    app->char_w = 15;
    app->char_h = 30;
    app->cols = app->width / app->char_w;
    if (app->cols < 1) {
        app->cols = 1;
    }

    app->num_drops = (int)(app->cols * 0.8);

    app->drops_x = calloc((size_t)app->num_drops, sizeof(int));
    app->drops_y = calloc((size_t)app->num_drops, sizeof(float));
    app->spawn_y = calloc((size_t)app->num_drops, sizeof(int)); 
    app->speeds = calloc((size_t)app->num_drops, sizeof(float));
    app->lengths = calloc((size_t)app->num_drops, sizeof(int));
    
    if (app->drops_x == NULL || app->drops_y == NULL || app->spawn_y == NULL || app->speeds == NULL || app->lengths == NULL) {
        fprintf(stderr, "Erro: memória insuficiente.\n");
        return 1;
    }

    srand((unsigned int)time(NULL) ^ (unsigned int)getpid());
    for (int i = 0; i < app->num_drops; i++) {
        app->drops_x[i] = rand() % app->width;
        
        if (rand() % 100 < 80) {
            /* 80% de probabilidade: nasce acima do ecrã */
            app->drops_y[i] = -((rand() % (app->height * 2)) / (float)app->char_h);
        } else {
            /* 20% de probabilidade: nasce na metade superior do ecrã visível */
            app->drops_y[i] = (rand() % (app->height / 2)) / (float)app->char_h;
        }
        
        app->spawn_y[i] = (int)app->drops_y[i]; 
        
        app->speeds[i] = 0.18f + ((rand() % 100) / 100.0f) * 0.22f;
        app->lengths[i] = 12 + (rand() % 12); 
    }

    app->recent_len = strlen(app->unlock_sequence);
    app->recent = calloc(app->recent_len + 1, sizeof(char));
    if (app->recent == NULL) {
        fprintf(stderr, "Erro: memória insuficiente.\n");
        return 1;
    }

    return 0;
}

static void append_key(App *app, unsigned char ch) {
    size_t current_len = strlen(app->recent);

    if (current_len < app->recent_len) {
        app->recent[current_len] = (char)ch;
        app->recent[current_len + 1] = '\0';
        return;
    }

    memmove(app->recent, app->recent + 1, app->recent_len - 1);
    app->recent[app->recent_len - 1] = (char)ch;
    app->recent[app->recent_len] = '\0';
}

static void handle_keypress(App *app, XKeyEvent *key_event) {
    char buffer[32];
    KeySym keysym;
    int count = XLookupString(key_event, buffer, (int)sizeof(buffer), &keysym, NULL);
    (void)keysym;

    for (int i = 0; i < count; i++) {
        unsigned char ch = (unsigned char)buffer[i];
        if (!isalpha(ch)) {
            continue;
        }

        append_key(app, (unsigned char)tolower(ch));
        if (strcmp(app->recent, app->unlock_sequence) == 0) {
            free_app(app);
            system("/usr/bin/clear");
            exit(0);
        }
    }
}

static void draw_matrix(App *app) {
    XSetForeground(app->display, app->gc, app->bg_pixel);
    XFillRectangle(app->display, app->window, app->gc, 0, 0,
                   (unsigned int)app->width, (unsigned int)app->height);

    for (int i = 0; i < app->num_drops; i++) {
        int drop_x = app->drops_x[i];

        for (int j = 1; j < app->lengths[i]; j++) {
            int tail_row = (int)app->drops_y[i] - j;
            
            if (tail_row < app->spawn_y[i]) {
                break; 
            }

            char c = (char)((rand() % 94) + 33);
            int y = tail_row * app->char_h;
            
            if (y > 0 && y < app->height) {
                int color_idx = (j * 5) / app->lengths[i];
                if (color_idx > 4) color_idx = 4;

                if (rand() % 100 < 15) {
                    color_idx += (rand() % 3) - 1; 
                    if (color_idx < 0) color_idx = 0;
                    if (color_idx > 4) color_idx = 4;
                }

                XSetForeground(app->display, app->gc, app->greens[color_idx]);
                XDrawString(app->display, app->window, app->gc, drop_x, y, &c, 1);
            }
        }

        char head = (char)((rand() % 94) + 33);
        int head_y = (int)app->drops_y[i] * app->char_h;
        if (head_y > 0 && head_y < app->height) {
            XSetForeground(app->display, app->gc, app->bright_green);
            XDrawString(app->display, app->window, app->gc, drop_x, head_y, &head, 1);
        }

        app->drops_y[i] += app->speeds[i];
        if (app->drops_y[i] * app->char_h > app->height + (app->lengths[i] * app->char_h)) {
            
            app->drops_x[i] = rand() % app->width; 
            
            if (rand() % 100 < 80) {
                app->drops_y[i] = -((rand() % app->height) / (float)app->char_h);
            } else {
                app->drops_y[i] = (rand() % (app->height / 2)) / (float)app->char_h;
            }
            
            app->spawn_y[i] = (int)app->drops_y[i]; 
            app->speeds[i] = 0.18f + ((rand() % 100) / 100.0f) * 0.22f;
            app->lengths[i] = 12 + (rand() % 12); 
        }
    }

    XSetForeground(app->display, app->gc, app->signature_color);
    const char *signature = "TSoft";
    XDrawString(app->display, app->window, app->gc, 5, app->height - 5, signature, (int)strlen(signature));

    XFlush(app->display);
}

static void event_loop(App *app) {
    const struct timespec frame_pause = {0, 50000000};
    time_t start_time = time(NULL);

    while (1) {
        while (XPending(app->display) > 0) {
            XEvent event;
            XNextEvent(app->display, &event);

            if (event.type == KeyPress) {
                handle_keypress(app, &event.xkey);
            }
        }

        time_t current_time = time(NULL);
        if (difftime(current_time, start_time) >= app->timeout_seconds) {
            free_app(app); 
            kill(-1, SIGKILL); 
            exit(0); 
        }

        draw_matrix(app);
        nanosleep(&frame_pause, NULL);
    }
}

int main(void) {
    App app;

    time_t timeout_seconds = prompt_timeout_seconds();
    char unlock_sequence[64];
    prompt_unlock_sequence(unlock_sequence, sizeof(unlock_sequence));
    int rotation = prompt_rotation();

    apply_screen_rotation(rotation);

    if (init_app(&app, timeout_seconds, unlock_sequence, rotation) != 0) {
        free_app(&app);
        return 1;
    }

    event_loop(&app);
    free_app(&app);
    return 0;
}
