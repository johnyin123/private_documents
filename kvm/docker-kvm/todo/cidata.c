#include <stdint.h>
#include <stdio.h>
#include <libisofs/libisofs.h>
/* ABI definition from libburn/libisofs documentation */
struct burn_source {
    int refcount;
    int (*read)(struct burn_source *, unsigned char *buffer, int size);
    int (*read_sub)(struct burn_source *, unsigned char *buffer, int size);
    off_t (*get_size)(struct burn_source *);
    int (*set_size)(struct burn_source *, off_t size);
    void (*free_data)(struct burn_source *);
    struct burn_source *next;
    void *data;
    int version;
    int (*read_xt)(struct burn_source *, unsigned char *buffer, int size);
    int (*cancel)(struct burn_source *source);
};
#include <unistd.h>
static int add_cloud_init_files(IsoImage *image, IsoDir *root, const char *src_dir) {
    const char *required_files[] = { "meta-data", "user-data" };
    const char *optional_files[] = { "network-config", "vendor-data" };
    char fname[4096];
    for (size_t i = 0; i < sizeof(required_files) / sizeof(required_files[0]); i++) {
        int n = snprintf(fname, sizeof(fname), "%s/%s", src_dir, required_files[i]);
        if (n < 0 || (size_t)n >= sizeof(fname)) { return -1; }
        if (iso_tree_add_node(image, root, fname, NULL) < 0) { return -1; }
    }
    for (size_t i = 0; i < sizeof(optional_files) / sizeof(optional_files[0]); i++) {
        int n = snprintf(fname, sizeof(fname), "%s/%s", src_dir, optional_files[i]);
        if (n < 0 || (size_t)n >= sizeof(fname)) { return -1; }
        if (access(fname, F_OK) == 0) {
            if (iso_tree_add_node(image, root, fname, NULL) < 0) { return -1; }
        }
    }
    return 0;
}

static int handle_request(const char *src_dir) {
    IsoImage *image = NULL;
    if (iso_image_new("cidata", &image) < 0) { return -1; }
    IsoDir *root = iso_image_get_root(image);
    if (add_cloud_init_files(image, root, src_dir) < 0) {
        iso_image_unref(image);
        return -2;
    }
    IsoWriteOpts *opts = NULL;
    if (iso_write_opts_new(&opts, 0) < 0) {
        iso_image_unref(image);
        return -3;
    }
    iso_write_opts_set_iso_level(opts, 3);
    iso_write_opts_set_iso1999(opts, 1);
    iso_write_opts_set_rockridge(opts, 1);

    struct burn_source *burn_src = NULL;
    int ret = iso_image_create_burn_source(image, opts, &burn_src);
    iso_write_opts_free(opts);
    if (ret < 0 || !burn_src) {
        iso_image_unref(image);
        return -4;
    }
    off_t iso_size = burn_src->get_size(burn_src);
    if (iso_size <= 0) {
        if (burn_src->free_data) burn_src->free_data(burn_src);
        free(burn_src);
        iso_image_unref(image);
        return -5;
    }

    unsigned char buf[2048];
    int bytes_read;
    ///////////
    FILE *fp = fopen("test.iso", "wb");
    while ((bytes_read = burn_src->read_xt(burn_src, buf, sizeof(buf)))>0) {
        fwrite(buf, 1, (size_t)bytes_read, fp);
    }
    fclose(fp);
    //////////
    if (burn_src->free_data) burn_src->free_data(burn_src);
    free(burn_src);
    iso_image_unref(image);
    return 1;
}
int main(int argc, char *argv[]) {
    //
    //gcc cidata.c  `pkg-config --libs libisofs-1`
    //
    if (iso_init() < 0) {
        fprintf(stderr, "Failed to initialize libisofs\n");
        return 1;
    }
    int ret = handle_request("/home/johnyin/disk/mygit/github_private/kvm/docker-kvm/todo/vmmanager/simple-kvm/work/cidata/f63275bc-0bca-4330-a8c2-1e77f0ee1789");
    fprintf(stderr, "ret %d\n", ret);
    iso_finish();
}
