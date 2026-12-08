/* webos-frame — Always Ready / Gallery Mode custom image & dashboard frame for LG webOS */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>
#include <algorithm>
#include <mutex>
#include <string>
#include <vector>
#include <glib.h>
#include <json-c/json.h>
#include <luna-service2/lunaservice.h>
#include <wayland-client.h>
#include "webos-shell-client-protocol.h"
#include "img_decode.h"

#define APPID     "com.impecabel.frame"
#define LOGF      "/tmp/webos-frame.log"
#define SAVE_IMG  "/tmp/webos-frame-current.img"
#define HTTP_PORT 8095
#define W         1920
#define H         1080

static void logmsg(const char *fmt, ...) {
    FILE *f = fopen(LOGF, "a");
    if (!f) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fclose(f);
}

/* --- Wayland globals --- */
static struct wl_display *dpy;
static struct wl_compositor *compositor;
static struct wl_shm *shm;
static struct wl_webos_shell *webos_shell;
static struct wl_shell *wl_shell_legacy;
static struct wl_surface *surface;
static struct wl_webos_shell_surface *shell_surface;
static struct wl_shell_surface *legacy_shell_surface;
static struct wl_buffer *blank_buffer;
static struct wl_buffer *draw_buffer[2];
static uint32_t *draw_pixels[2];
static int cur_buf = 0;
static GMainLoop *g_loop = NULL;
static LSHandle *ls = NULL;

/* --- Frame state --- */
static std::mutex g_img_mtx;
static DecodedImage g_img;
static bool g_has_image = false;
static bool g_gallery_visible = false;
static bool g_showing = false;
static double g_dim = 0.85;
static int g_shift_idx = 0;
static const int SHIFT_OFF[4][2] = {{0, 0}, {2, 0}, {2, 2}, {0, 2}};

static void unmap_surface() {
    if (!surface || !blank_buffer || !g_showing) return;
    wl_surface_attach(surface, blank_buffer, 0, 0);
    wl_surface_damage(surface, 0, 0, W, H);
    wl_surface_commit(surface);
    wl_display_flush(dpy);
    g_showing = false;
}

static void render_and_show() {
    if (!surface || !draw_buffer[0] || !draw_buffer[1]) return;
    std::lock_guard<std::mutex> lk(g_img_mtx);
    if (!g_has_image || !g_gallery_visible) {
        unmap_surface();
        return;
    }
    if (shell_surface) {
        wl_webos_shell_surface_set_state(shell_surface, 3);
    }
    int idx = 1 - cur_buf;
    render_to_argb8888(g_img, draw_pixels[idx], W, H, g_dim,
                       SHIFT_OFF[g_shift_idx][0], SHIFT_OFF[g_shift_idx][1]);
    wl_surface_attach(surface, draw_buffer[idx], 0, 0);
    wl_surface_damage(surface, 0, 0, W, H);
    wl_surface_commit(surface);
    wl_display_flush(dpy);
    cur_buf = idx;
    g_showing = true;
}

static gboolean idle_refresh_cb(gpointer data) {
    (void)data;
    render_and_show();
    return FALSE;
}

static gboolean pixel_shift_cb(gpointer data) {
    (void)data;
    if (g_showing && g_has_image && g_gallery_visible) {
        g_shift_idx = (g_shift_idx + 1) & 3;
        render_and_show();
    }
    return TRUE;
}

/* --- LS2 Foreground Window Monitor --- */
static bool fg_win_cb(LSHandle *h, LSMessage *msg, void *ctx) {
    (void)h; (void)ctx;
    const char *p = LSMessageGetPayload(msg);
    if (!p) return true;
    json_object *root = json_tokener_parse(p);
    if (!root) return true;

    bool has_gallery = false;
    bool covered_by_ui = false;
    json_object *wins = NULL;
    if (json_object_object_get_ex(root, "windows", &wins) &&
        json_object_is_type(wins, json_type_array)) {
        size_t n = json_object_array_length(wins);
        for (size_t i = 0; i < n; i++) {
            json_object *w = json_object_array_get_idx(wins, i);
            json_object *aid = NULL;
            if (w && json_object_object_get_ex(w, "appId", &aid) && aid) {
                const char *s = json_object_get_string(aid);
                if (!s) continue;
                if (strcmp(s, "com.webos.app.lifeonscreen") == 0) {
                    has_gallery = true;
                } else if (strcmp(s, "com.webos.app.home") == 0 ||
                           strcmp(s, "com.webos.app.quicksettings") == 0) {
                    covered_by_ui = true;
                }
            }
        }
    }
    json_object_put(root);

    bool should_show = has_gallery && !covered_by_ui;
    if (should_show != g_gallery_visible) {
        g_gallery_visible = should_show;
        logmsg("frame: gallery_visible=%d\n", g_gallery_visible ? 1 : 0);
        render_and_show();
    }
    return true;
}

/* --- Lightweight HTTP Server (port 8095) --- */
static void send_http(int fd, int code, const char *ctype, const std::string &body) {
    char hdr[512];
    int n = snprintf(hdr, sizeof(hdr),
                     "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                     "Connection: close\r\n\r\n",
                     code, code == 200 ? "OK" : "Bad Request", ctype, body.size());
    send(fd, hdr, (size_t)n, MSG_NOSIGNAL);
    if (!body.empty()) send(fd, body.data(), body.size(), MSG_NOSIGNAL);
}

static void handle_http_client(int cfd) {
    struct timeval tv{2, 0};
    setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    std::vector<uint8_t> req;
    char buf[8192];
    ssize_t r;
    size_t hdr_end = std::string::npos;
    size_t content_len = 0;

    while ((r = recv(cfd, buf, sizeof(buf), 0)) > 0) {
        req.insert(req.end(), (uint8_t *)buf, (uint8_t *)buf + r);
        if (hdr_end == std::string::npos && req.size() >= 4) {
            std::string head((const char *)req.data(), std::min<size_t>(req.size(), 8192));
            size_t pos = head.find("\r\n\r\n");
            if (pos != std::string::npos) {
                hdr_end = pos + 4;
                const char *cl = strcasestr(head.c_str(), "Content-Length:");
                if (cl) content_len = (size_t)strtoul(cl + 15, NULL, 10);
                if (content_len > 16 * 1024 * 1024) {
                    send_http(cfd, 400, "application/json", "{\"error\":\"too large\"}");
                    close(cfd);
                    return;
                }
            }
        }
        if (hdr_end != std::string::npos && req.size() >= hdr_end + content_len) break;
        if (req.size() > 16 * 1024 * 1024 + 8192) break;
    }

    if (hdr_end == std::string::npos) {
        close(cfd);
        return;
    }

    std::string head((const char *)req.data(), hdr_end);
    char method[16] = "", path[256] = "";
    sscanf(head.c_str(), "%15s %255s", method, path);

    if (strcmp(method, "GET") == 0 && strncmp(path, "/status", 7) == 0) {
        char resp[256];
        std::lock_guard<std::mutex> lk(g_img_mtx);
        snprintf(resp, sizeof(resp),
                 "{\"galleryVisible\":%s,\"hasImage\":%s,\"showing\":%s,\"dim\":%.2f,\"imgW\":%d,\"imgH\":%d}\n",
                 g_gallery_visible ? "true" : "false",
                 g_has_image ? "true" : "false",
                 g_showing ? "true" : "false",
                 g_dim, g_img.w, g_img.h);
        send_http(cfd, 200, "application/json", resp);
    } else if (strcmp(method, "POST") == 0 && strncmp(path, "/image", 6) == 0) {
        const uint8_t *body = req.data() + hdr_end;
        size_t blen = (req.size() > hdr_end) ? std::min(content_len, req.size() - hdr_end) : 0;
        DecodedImage dec;
        if (blen > 0 && decode_image_mem(body, blen, dec)) {
            {
                std::lock_guard<std::mutex> lk(g_img_mtx);
                g_img = std::move(dec);
                g_has_image = true;
            }
            FILE *sf = fopen(SAVE_IMG, "wb");
            if (sf) { fwrite(body, 1, blen, sf); fclose(sf); }
            g_idle_add(idle_refresh_cb, NULL);
            logmsg("frame: image updated %dx%d (%zu bytes)\n", g_img.w, g_img.h, blen);
            send_http(cfd, 200, "application/json", "{\"ok\":true}\n");
        } else {
            send_http(cfd, 400, "application/json", "{\"ok\":false,\"error\":\"invalid png/jpeg\"}\n");
        }
    } else if (strcmp(method, "POST") == 0 && strncmp(path, "/clear", 6) == 0) {
        {
            std::lock_guard<std::mutex> lk(g_img_mtx);
            g_has_image = false;
            g_img.rgba.clear();
            g_img.w = g_img.h = 0;
        }
        unlink(SAVE_IMG);
        g_idle_add(idle_refresh_cb, NULL);
        send_http(cfd, 200, "application/json", "{\"ok\":true}\n");
    } else if (strcmp(method, "POST") == 0 && strncmp(path, "/config", 7) == 0) {
        const char *dp = strstr(path, "dim=");
        if (dp) {
            double d = atof(dp + 4);
            if (d >= 0.05 && d <= 1.0) g_dim = d;
        }
        g_idle_add(idle_refresh_cb, NULL);
        send_http(cfd, 200, "application/json", "{\"ok\":true}\n");
    } else {
        send_http(cfd, 404, "application/json", "{\"error\":\"not found\"}\n");
    }
    close(cfd);
}

static void *http_thread(void *arg) {
    (void)arg;
    int sfd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (sfd < 0) return NULL;
    int one = 1;
    setsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in sa{};
    sa.sin_family = AF_INET;
    sa.sin_port = htons(HTTP_PORT);
    sa.sin_addr.s_addr = INADDR_ANY;
    if (bind(sfd, (struct sockaddr *)&sa, sizeof(sa)) < 0 || listen(sfd, 8) < 0) {
        logmsg("frame: http bind failed port=%d errno=%d\n", HTTP_PORT, errno);
        close(sfd);
        return NULL;
    }
    logmsg("frame: http listening on :%d\n", HTTP_PORT);
    while (true) {
        int cfd = accept4(sfd, NULL, NULL, SOCK_CLOEXEC);
        if (cfd >= 0) handle_http_client(cfd);
    }
    return NULL;
}

/* --- Wayland setup --- */
static void legacy_ping(void *d, struct wl_shell_surface *s, uint32_t serial) { (void)d; wl_shell_surface_pong(s, serial); }
static void legacy_configure(void *d, struct wl_shell_surface *s, uint32_t e, int32_t w, int32_t h) { (void)d;(void)s;(void)e;(void)w;(void)h; }
static void legacy_popup_done(void *d, struct wl_shell_surface *s) { (void)d; (void)s; }
static const struct wl_shell_surface_listener legacy_shell_listener = { legacy_ping, legacy_configure, legacy_popup_done };

static void shell_state_changed(void *d, struct wl_webos_shell_surface *s, uint32_t st) {
    (void)d; (void)s;
    logmsg("frame: shell_state=%u\n", st);
}
static void shell_position_changed(void *d, struct wl_webos_shell_surface *s, int32_t x, int32_t y) { (void)d;(void)s;(void)x;(void)y; }
static void shell_close(void *d, struct wl_webos_shell_surface *s) { (void)d;(void)s; if (g_loop) g_main_loop_quit(g_loop); }
static void shell_exposed(void *d, struct wl_webos_shell_surface *s, struct wl_array *r) { (void)d;(void)s;(void)r; }
static void shell_state_about_to_change(void *d, struct wl_webos_shell_surface *s, uint32_t st) { (void)d;(void)s;(void)st; }
static const struct wl_webos_shell_surface_listener shell_surface_listener = {
    shell_state_changed, shell_position_changed, shell_close, shell_exposed, shell_state_about_to_change
};

static void registry_global(void *d, struct wl_registry *r, uint32_t name, const char *iface, uint32_t v) {
    (void)d; (void)v;
    if (!strcmp(iface, wl_compositor_interface.name)) compositor = (wl_compositor *)wl_registry_bind(r, name, &wl_compositor_interface, 1);
    else if (!strcmp(iface, wl_shm_interface.name)) shm = (wl_shm *)wl_registry_bind(r, name, &wl_shm_interface, 1);
    else if (!strcmp(iface, wl_webos_shell_interface.name)) webos_shell = (wl_webos_shell *)wl_registry_bind(r, name, &wl_webos_shell_interface, 1);
    else if (!strcmp(iface, wl_shell_interface.name)) wl_shell_legacy = (wl_shell *)wl_registry_bind(r, name, &wl_shell_interface, 1);
}
static void registry_global_remove(void *d, struct wl_registry *r, uint32_t name) { (void)d;(void)r;(void)name; }
static const struct wl_registry_listener registry_listener = { registry_global, registry_global_remove };

static struct wl_buffer *make_shm_buffer(const char *shm_name, uint32_t **out_px) {
    int stride = W * 4, size = stride * H;
    int fd = shm_open(shm_name, O_CREAT | O_RDWR, 0600);
    if (fd < 0) return NULL;
    ftruncate(fd, size);
    void *mem = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, size);
    struct wl_buffer *buf = wl_shm_pool_create_buffer(pool, 0, W, H, stride, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    shm_unlink(shm_name);
    close(fd);
    if (mem == MAP_FAILED) return NULL;
    memset(mem, 0, size);
    if (out_px) *out_px = (uint32_t *)mem;
    return buf;
}

struct WaylandGSource { GSource base; GPollFD pfd; struct wl_display *dpy; };
static gboolean wl_src_prepare(GSource *src, gint *timeout) {
    WaylandGSource *ws = (WaylandGSource *)src;
    *timeout = -1;
    while (wl_display_prepare_read(ws->dpy) != 0) {
        if (wl_display_dispatch_pending(ws->dpy) < 0) { if (g_loop) g_main_loop_quit(g_loop); return FALSE; }
    }
    if (wl_display_flush(ws->dpy) < 0 && errno != EAGAIN) wl_display_cancel_read(ws->dpy);
    return FALSE;
}
static gboolean wl_src_check(GSource *src) {
    WaylandGSource *ws = (WaylandGSource *)src;
    if (ws->pfd.revents & G_IO_IN) {
        if (wl_display_read_events(ws->dpy) < 0) { if (g_loop) g_main_loop_quit(g_loop); return FALSE; }
        return TRUE;
    }
    wl_display_cancel_read(ws->dpy);
    return FALSE;
}
static gboolean wl_src_dispatch(GSource *src, GSourceFunc cb, gpointer data) {
    (void)cb; (void)data;
    WaylandGSource *ws = (WaylandGSource *)src;
    if (wl_display_dispatch_pending(ws->dpy) < 0 && g_loop) g_main_loop_quit(g_loop);
    return TRUE;
}
static GSourceFuncs wl_src_funcs = { wl_src_prepare, wl_src_check, wl_src_dispatch, NULL, NULL, NULL };

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    logmsg("frame: starting\n");
    if (!getenv("XDG_RUNTIME_DIR")) setenv("XDG_RUNTIME_DIR", "/tmp/xdg", 1);
    if (!getenv("WAYLAND_DISPLAY")) setenv("WAYLAND_DISPLAY", "wayland-0", 1);

    /* Load persisted image if present */
    FILE *sf = fopen(SAVE_IMG, "rb");
    if (sf) {
        fseek(sf, 0, SEEK_END);
        long sz = ftell(sf);
        fseek(sf, 0, SEEK_SET);
        if (sz > 0 && sz < 16 * 1024 * 1024) {
            std::vector<uint8_t> buf((size_t)sz);
            if (fread(buf.data(), 1, (size_t)sz, sf) == (size_t)sz &&
                decode_image_mem(buf.data(), buf.size(), g_img)) {
                g_has_image = true;
            }
        }
        fclose(sf);
    }

    dpy = wl_display_connect(NULL);
    if (!dpy) { logmsg("frame: no wayland\n"); return 1; }
    struct wl_registry *reg = wl_display_get_registry(dpy);
    wl_registry_add_listener(reg, &registry_listener, NULL);
    wl_display_roundtrip(dpy);
    if (!compositor || !shm || !webos_shell) return 1;

    surface = wl_compositor_create_surface(compositor);
    struct wl_region *empty = wl_compositor_create_region(compositor);
    wl_surface_set_input_region(surface, empty);
    wl_region_destroy(empty);

    if (wl_shell_legacy) {
        legacy_shell_surface = wl_shell_get_shell_surface(wl_shell_legacy, surface);
        wl_shell_surface_add_listener(legacy_shell_surface, &legacy_shell_listener, NULL);
        wl_shell_surface_set_toplevel(legacy_shell_surface);
        wl_shell_surface_set_fullscreen(legacy_shell_surface, WL_SHELL_SURFACE_FULLSCREEN_METHOD_DEFAULT, 0, NULL);
    }
    shell_surface = wl_webos_shell_get_shell_surface(webos_shell, surface);
    wl_webos_shell_surface_add_listener(shell_surface, &shell_surface_listener, NULL);
    wl_webos_shell_surface_set_property(shell_surface, "appId", APPID);
    wl_webos_shell_surface_set_property(shell_surface, "displayAffinity", "0");
    wl_webos_shell_surface_set_property(shell_surface, "_WEBOS_APPID", APPID);
    wl_webos_shell_surface_set_property(shell_surface, "_WEBOS_WINDOW_TYPE", "_WEBOS_WINDOW_TYPE_SYSTEM_UI");
    wl_webos_shell_surface_set_property(shell_surface, "needFocus", "false");
    wl_webos_shell_surface_set_state(shell_surface, 3);
    wl_webos_shell_surface_set_key_mask(shell_surface, 0);
    wl_display_roundtrip(dpy);

    blank_buffer = make_shm_buffer("/webos-frame-blank", NULL);
    draw_buffer[0] = make_shm_buffer("/webos-frame-0", &draw_pixels[0]);
    draw_buffer[1] = make_shm_buffer("/webos-frame-1", &draw_pixels[1]);
    if (!blank_buffer || !draw_buffer[0] || !draw_buffer[1]) return 1;

    wl_surface_attach(surface, blank_buffer, 0, 0);
    wl_surface_damage(surface, 0, 0, W, H);
    wl_surface_commit(surface);
    wl_display_flush(dpy);

    LSError err;
    LSErrorInit(&err);
    if (!LSRegister(APPID, &ls, &err)) {
        logmsg("frame: LSRegister failed: %s\n", err.message);
        return 1;
    }
    g_loop = g_main_loop_new(NULL, FALSE);
    LSGmainAttach(ls, g_loop, &err);
    LSCall(ls, "luna://com.webos.surfacemanager/getForegroundWindowInfo",
           "{\"subscribe\":true}", fg_win_cb, NULL, NULL, &err);

    pthread_t thr;
    pthread_create(&thr, NULL, http_thread, NULL);
    g_timeout_add(60000, pixel_shift_cb, NULL);

    WaylandGSource *ws = (WaylandGSource *)g_source_new(&wl_src_funcs, sizeof(WaylandGSource));
    ws->dpy = dpy;
    ws->pfd.fd = wl_display_get_fd(dpy);
    ws->pfd.events = G_IO_IN;
    ws->pfd.revents = 0;
    g_source_add_poll(&ws->base, &ws->pfd);
    g_source_attach(&ws->base, NULL);
    g_source_unref(&ws->base);

    g_main_loop_run(g_loop);
    return 0;
}
