#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Use libc for memory functions; skip freestanding shims */
#define H264BSD_FREESTANDING_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "/workspace/chats/b8659330e391d0c5ee8d2f37/src/user/h264bsd_all.c"

int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "/tmp/firstframe.annexb";
    FILE *f = fopen(path, "rb");
    if (!f) { perror("fopen"); return 1; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *data = malloc(sz);
    fread(data, 1, sz, f);
    fclose(f);

    storage_t storage;
    h264bsdInitStorage(&storage);
    h264bsdInit(&storage, 0); /* noOutputReordering=0 */

    u32 picId = 0, numErrMbs = 0;
    int got_picture = 0;
    u8 *yuv = 0;
    u32 isIdr = 0;
    u32 ret = H264BSD_RDY;

    unsigned char *bufptr = data;
    int remaining = (int)sz;
    for (int nal_iter = 0; nal_iter < 64 && remaining > 0; nal_iter++) {
        u32 readBytes = 0;
        ret = h264bsdDecode(&storage, bufptr, (u32)remaining, 0, &readBytes);
        printf("iter=%d ret=%d readBytes=%u remaining=%d\n", nal_iter, (int)ret, readBytes, remaining);
        if (ret == H264BSD_PARAM_SET_ERROR) { printf("PARAM_SET_ERROR, break\n"); break; }
        if (readBytes > 0 && readBytes <= (u32)remaining) {
            bufptr += readBytes;
            remaining -= (int)readBytes;
        } else if (ret == H264BSD_HDRS_RDY) {
            printf("  HDRS_RDY, retry same buffer\n");
        } else {
            printf("  consumed whole or unknown, stop\n");
            remaining = 0;
        }
        yuv = h264bsdNextOutputPicture(&storage, &picId, &isIdr, &numErrMbs);
        if (yuv) { got_picture = 1; printf("  GOT PICTURE picId=%u isIdr=%u\n", picId, isIdr); break; }
        if (ret == H264BSD_PIC_RDY) {
            yuv = h264bsdNextOutputPicture(&storage, &picId, &isIdr, &numErrMbs);
            if (yuv) { got_picture = 1; printf("  GOT PICTURE (after PIC_RDY) picId=%u isIdr=%u\n", picId, isIdr); break; }
        }
    }
    if (!got_picture) {
        printf("Flushing DPB...\n");
        h264bsdFlushDpb(storage.dpb);
        yuv = h264bsdNextOutputPicture(&storage, &picId, &isIdr, &numErrMbs);
        if (yuv) { got_picture = 1; printf("GOT PICTURE after flush picId=%u isIdr=%u\n", picId, isIdr); }
    }

    printf("got_picture=%d\n", got_picture);
    if (got_picture && yuv) {
        u32 w = h264bsdPicWidth(&storage) * 16;
        u32 h = h264bsdPicHeight(&storage) * 16;
        printf("dimensions: %ux%u\n", w, h);
    }
    return 0;
}