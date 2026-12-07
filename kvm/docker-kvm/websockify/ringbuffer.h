#ifndef __RINGBUFFER_H_085609_4060399762__INC__
#define __RINGBUFFER_H_085609_4060399762__INC__
#ifdef __cplusplus
extern "C" {
#endif

#ifdef HAVE_CONFIG_H
#  include "config.h"
#endif

#include <stdbool.h>
#include <string.h>
#include <unistd.h>
struct ringbuffer {
    void *data;
    size_t size;
    size_t read_pos;
    size_t write_pos;
};
static inline size_t min_size(size_t a, size_t b) { return a < b ? a : b; }
static inline void rb_reset(struct ringbuffer *rb) { rb->write_pos = rb->read_pos = 0; }
static inline size_t rb_len(const struct ringbuffer *rb) { return rb->write_pos - rb->read_pos; }
static inline bool rb_is_empty(const struct ringbuffer *rb) { return rb->read_pos == rb->write_pos; }
static inline bool rb_is_full(const struct ringbuffer *rb) { return rb_len(rb) == rb->size; }
static inline size_t rb_space_left(const struct ringbuffer *rb) { return rb->size - rb_len(rb); }
static inline size_t floor_power_of_2(size_t n) {
    if (!n) { return 0; }
    size_t p = 1;
    while (p <= n / 2) { p <<= 1; }
    return p;
}
static inline bool rb_create(struct ringbuffer *rb, void *buf, size_t size) {
    if (!rb || !buf) { return false; }
    size = floor_power_of_2(size);
    if (size < 2) { return false; }
    rb->data = buf;
    rb->size = size;
    rb_reset(rb);
    return true;
}
static inline size_t rb_put(struct ringbuffer *rb, const void *buffer, size_t len) {
    len = min_size(len, rb_space_left(rb));
    if (!len) { return 0; }
    size_t pos = rb->write_pos & (rb->size - 1);
    size_t first = min_size(len, rb->size - pos);
    memcpy(rb->data + pos, buffer, first);
    if (len > first) { memcpy(rb->data, (const char *)buffer + first, len - first); }
    rb->write_pos += len;
    return len;
}
static inline ssize_t rb_from_dev(int fd, struct ringbuffer *rb, size_t len) {
    len = min_size(len, rb_space_left(rb));
    if (!len) { return 0; }
    size_t pos = rb->write_pos & (rb->size - 1);
    size_t first = min_size(len, rb->size - pos);
    ssize_t n = read(fd, rb->data + pos, first);
    if (n <= 0) { return n; }
    rb->write_pos += n;
    if ((size_t)n < first || (size_t)n == len) { return n; }
    ssize_t m = read(fd, rb->data, len - first);
    if (m > 0) { rb->write_pos += m; }
    return n + (m > 0 ? m : 0);
}
static inline size_t rb_to_dev(int fd, struct ringbuffer *rb, size_t len) {
    len = min_size(len, rb_len(rb));
    if (!len) { return 0; }
    size_t pos = rb->read_pos & (rb->size - 1);
    size_t first = min_size(len, rb->size - pos);
    ssize_t n = write(fd, rb->data + pos, first);
    if (n <= 0) { return n; }
    rb->read_pos += n;
    if ((size_t)n < first || (size_t)n == len) { return n; }
    ssize_t m = write(fd, rb->data, len - first);
    if (m > 0) { rb->read_pos += m; }
    return n + (m > 0 ? m : 0);
}
/*
 * Returns:
 *   > 0 : bytes sent
 *     0 : empty buffer
 *    -1 : fatal error
 * EAGAIN/EWOULDBLOCK returns bytes already sent,
 * or -1 if no bytes were sent.
 */
static inline ssize_t rb_to_sock(int fd, struct ringbuffer *rb, size_t len) {
    len = min_size(len, rb_len(rb));
    if (!len) { return 0; }
    size_t total = 0;
    while (total < len) {
        size_t pos = rb->read_pos & (rb->size - 1);
        size_t nmax = min_size(len - total, rb->size - pos);
        ssize_t n = send(fd, (uint8_t *)rb->data + pos, nmax, MSG_NOSIGNAL);
        if (n > 0) {
            rb->read_pos += (size_t)n;
            total += (size_t)n;
            continue;
        }
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            return total ? (ssize_t)total : -1;
        return -1;
    }
    return (ssize_t)total;
}

static inline size_t rb_get(struct ringbuffer *rb, void *buffer, size_t len) {
    len = min_size(len, rb_len(rb));
    if (!len) { return 0; }
    size_t pos = rb->read_pos & (rb->size - 1);
    size_t first = min_size(len, rb->size - pos);
    memcpy(buffer, rb->data + pos, first);
    if (len > first) { memcpy(buffer + first, rb->data, len - first); }
    rb->read_pos += len;
    return len;
}
static inline size_t rb_peek(const struct ringbuffer *rb, size_t offset, void *dst, size_t len) {
    size_t available = rb_len(rb);
    if (offset >= available) { return 0; }
    len = min_size(len, available - offset);
    size_t pos = (rb->read_pos + offset) & (rb->size - 1);
    size_t first = min_size(len, rb->size - pos);
    memcpy(dst, rb->data + pos, first);
    if (len > first) { memcpy((uint8_t *)dst + first, rb->data, len - first); }
    return len;
}
static inline size_t rb_drop(struct ringbuffer *rb, size_t len) {
    len = min_size(len, rb_len(rb));
    rb->read_pos += len;
    return len;
}

#ifdef __cplusplus
}
#endif
#endif
