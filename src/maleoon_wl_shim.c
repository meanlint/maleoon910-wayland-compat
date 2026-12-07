#include <stdint.h>
#include <pthread.h>

#define TABLE_SIZE 4096
struct entry {
    void *ptr;
    int refcount;
};
static struct entry table[TABLE_SIZE];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static inline unsigned int hash_ptr(void *p) {
    uintptr_t v = (uintptr_t)p;
    v ^= v >> 16;
    v *= 0x45d9f3b;
    v ^= v >> 16;
    return (unsigned int)(v & (TABLE_SIZE - 1));
}

void wl_proxy_ref(void *proxy) {
    if (!proxy) return;
    pthread_mutex_lock(&lock);
    unsigned int idx = hash_ptr(proxy);
    for (int i = 0; i < TABLE_SIZE; i++) {
        unsigned int slot = (idx + i) & (TABLE_SIZE - 1);
        if (table[slot].ptr == proxy) {
            table[slot].refcount++;
            pthread_mutex_unlock(&lock);
            return;
        }
        if (table[slot].ptr == NULL) {
            table[slot].ptr = proxy;
            table[slot].refcount = 2;
            pthread_mutex_unlock(&lock);
            return;
        }
    }
    pthread_mutex_unlock(&lock);
}

void wl_proxy_unref(void *proxy) {
    if (!proxy) return;
    pthread_mutex_lock(&lock);
    unsigned int idx = hash_ptr(proxy);
    for (int i = 0; i < TABLE_SIZE; i++) {
        unsigned int slot = (idx + i) & (TABLE_SIZE - 1);
        if (table[slot].ptr == proxy) {
            if (table[slot].refcount > 1) {
                table[slot].refcount--;
            } else {
                table[slot].ptr = NULL;
                table[slot].refcount = 0;
            }
            pthread_mutex_unlock(&lock);
            return;
        }
        if (table[slot].ptr == NULL) break;
    }
    pthread_mutex_unlock(&lock);
}

int wl_proxy_get_refcount(void *proxy) {
    if (!proxy) return 0;
    pthread_mutex_lock(&lock);
    unsigned int idx = hash_ptr(proxy);
    for (int i = 0; i < TABLE_SIZE; i++) {
        unsigned int slot = (idx + i) & (TABLE_SIZE - 1);
        if (table[slot].ptr == proxy) {
            int rc = table[slot].refcount;
            pthread_mutex_unlock(&lock);
            return rc > 0 ? rc : 1;
        }
        if (table[slot].ptr == NULL) break;
    }
    pthread_mutex_unlock(&lock);
    return 1;
}
