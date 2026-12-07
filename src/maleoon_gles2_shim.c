#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

#define GL_EXTENSIONS     0x1F03
#define GL_NUM_EXTENSIONS 0x821D

static void *hisi(void) {
    static void *h = NULL;
    if (!h) h = dlopen("/usr/lib64/maleoon910/libGFX_hisi.so.0.8.0", RTLD_LAZY | RTLD_GLOBAL);
    return h;
}

static const char *const extra_list[] = {
    "GL_EXT_unpack_subimage",
    "GL_EXT_map_buffer_range",
};
static const int extra_count = (int)(sizeof(extra_list) / sizeof(extra_list[0]));

static pthread_mutex_t ext_lock = PTHREAD_MUTEX_INITIALIZER;
static char *cached_exts = NULL;

const unsigned char *glGetString(unsigned int name) {
    const unsigned char *(*fn)(unsigned int) = dlsym(hisi(), "glGetString");
    const unsigned char *r = fn(name);
    if (name == GL_EXTENSIONS && r) {
        pthread_mutex_lock(&ext_lock);
        if (!cached_exts) {
            size_t len = strlen((const char *)r) + 1;
            for (int i = 0; i < extra_count; i++) len += strlen(extra_list[i]) + 1;
            cached_exts = malloc(len);
            if (cached_exts) {
                strcpy(cached_exts, (const char *)r);
                for (int i = 0; i < extra_count; i++) {
                    if (!strstr(cached_exts, extra_list[i])) {
                        strcat(cached_exts, " ");
                        strcat(cached_exts, extra_list[i]);
                    }
                }
            }
        }
        const unsigned char *ret = cached_exts ? (const unsigned char *)cached_exts : r;
        pthread_mutex_unlock(&ext_lock);
        return ret;
    }
    return r;
}

void glGetIntegerv(unsigned int pname, int *data) {
    void (*fn)(unsigned int, int *) = dlsym(hisi(), "glGetIntegerv");
    fn(pname, data);
    if (pname == GL_NUM_EXTENSIONS && data && *data > 0) {
        *data += extra_count;
    }
}

const unsigned char *glGetStringi(unsigned int name, unsigned int index) {
    void (*get_int)(unsigned int, int *) = dlsym(hisi(), "glGetIntegerv");
    const unsigned char *(*fn)(unsigned int, unsigned int) = dlsym(hisi(), "glGetStringi");
    if (name == GL_EXTENSIONS) {
        int base_n = 0;
        get_int(GL_NUM_EXTENSIONS, &base_n);
        if (base_n > 0 && (int)index >= base_n && (int)index < base_n + extra_count) {
            return (const unsigned char *)extra_list[(int)index - base_n];
        }
    }
    return fn(name, index);
}

void glShaderSource(unsigned int shader, int count, const char *const *string, const int *length) {
    void (*fn)(unsigned int, int, const char *const *, const int *) = dlsym(hisi(), "glShaderSource");
    if (count > 0 && string) {
        size_t total = 0;
        for (int i = 0; i < count; i++) {
            if (!string[i]) continue;
            total += (length && length[i] >= 0) ? (size_t)length[i] : strlen(string[i]);
        }
        char *buf = malloc(total + 64);
        if (buf) {
            size_t pos = 0;
            for (int i = 0; i < count; i++) {
                if (!string[i]) continue;
                size_t n = (length && length[i] >= 0) ? (size_t)length[i] : strlen(string[i]);
                memcpy(buf + pos, string[i], n);
                pos += n;
            }
            buf[pos] = 0;
            char *ver = strstr(buf, "#version 300 es");
            if (ver && strstr(buf, "texture2D")) {
                char *nl = strchr(ver, 10);
                if (nl) {
                    const char *inj = "\n#define texture2D texture\n";
                    size_t inj_len = strlen(inj);
                    char *patched = malloc(pos + inj_len + 1);
                    if (patched) {
                        size_t prefix = (size_t)(nl - buf);
                        memcpy(patched, buf, prefix);
                        memcpy(patched + prefix, inj, inj_len);
                        memcpy(patched + prefix + inj_len, nl + 1, pos - prefix);
                        const char *pptr = patched;
                        fn(shader, 1, &pptr, NULL);
                        free(patched);
                        free(buf);
                        return;
                    }
                }
            }
            free(buf);
        }
    }
    fn(shader, count, string, length);
}
