#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <unistd.h>
#define min(x,y) ({            \
        typeof(x) _x = (x);    \
        typeof(y) _y = (y);    \
        (void) (&_x == &_y);   \
        _x < _y ? _x : _y; })

struct ringbuffer {
    void *data;
    unsigned int size;
    unsigned int read_pos;
    unsigned int write_pos;
};

static inline int is_power_of_2(unsigned long n) {
    return (n != 0 && ((n & (n - 1)) == 0));
}
bool ringbuffer_create(struct ringbuffer *rb, void *buf, size_t size) {
    if ((!rb) || (!is_power_of_2(size))) { return false; }
    rb->data = buf;
    rb->size = size;
    rb->read_pos = 0;
    rb->write_pos = 0;
    return true;
}
unsigned int ringbuffer_put(struct ringbuffer *rb, const char *buffer, unsigned int len)   {   
    unsigned int l;   
    len = min(len, rb->size - rb->write_pos + rb->read_pos);   
    /* first put the data starting from write_pos to buffer end */   
    l = min(len, rb->size - (rb->write_pos & (rb->size - 1)));   
    memcpy(rb->data + (rb->write_pos & (rb->size - 1)), buffer, l);   
    /* then put the rest (if any) at the beginning of the buffer */   
    memcpy(rb->data, buffer + l, len - l);
    rb->write_pos += len;   
    return len;   
}  
ssize_t ringbuffer_from_dev(int fd, struct ringbuffer *rb, unsigned int len) {
    unsigned int l;   
    ssize_t ret, total;
    total = 0;
    len = min(len, rb->size - rb->write_pos + rb->read_pos); 
    l = min(len, rb->size - (rb->write_pos & (rb->size - 1)));   
    ret = read(fd, rb->data + (rb->write_pos & (rb->size - 1)), l);
    if (ret < 0) { return ret; }
    total = ret;
    if (total < l) {
        rb->write_pos += total;   
        return total;
    }
    if (len -l) {
        ret = read(fd, rb->data, len - l);
        if (ret < 0) { return ret; }
        total += ret;
    }
    rb->write_pos += total;   
    return total;   
}
unsigned int ringbuffer_get(struct ringbuffer *rb, char *buffer, unsigned int len) {
    unsigned int l;
    len = min(len, rb->write_pos - rb->read_pos);
    /* first get the data from rb->read_pos until the end of the buffer */
    l = min(len, rb->size - (rb->read_pos & (rb->size - 1)));
    memcpy(buffer, rb->data + (rb->read_pos & (rb->size - 1)), l);
    /* then get the rest (if any) from the beginning of the buffer */
    memcpy(buffer + l, rb->data, len - l);
    rb->read_pos += len;
    return len;
}
unsigned int ringbuffer_to_socket(int socket_fd, struct ringbuffer *rb, unsigned int len) {
    unsigned int l;
    unsigned int send_num;
    len = min(len, rb->write_pos - rb->read_pos);
    l = min(len, rb->size - (rb->read_pos & (rb->size - 1)));
    send_num = send(socket_fd, rb->data + (rb->read_pos & (rb->size - 1)), l, 0); 
    if (send_num < 0){ 
        perror("send()");
        exit(1);
    }
    if (len - l) {
        send_num = send(socket_fd, rb->data, len - l, 0); 
        if (send_num < 0){ 
            perror("send()");
            exit(1);
        }
    }
    rb->read_pos += len;
    return len;
}
void ringbuffer_reset(struct ringbuffer *rb) {
    rb->write_pos = rb->read_pos = 0;
}
unsigned int ringbuffer_is_empty(struct ringbuffer *rb) {
    return rb->read_pos == rb->write_pos;
}
unsigned int ringbuffer_is_full(struct ringbuffer *rb) {
    return rb->size == rb->write_pos -  rb->read_pos;
}
unsigned int ringbuffer_len(struct ringbuffer *rb) {
    return rb->write_pos -  rb->read_pos;
}
unsigned int ringbuffer_space_left(struct ringbuffer *rb) {
    return rb->size - rb->write_pos + rb->read_pos;
}
