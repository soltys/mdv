/* MessagePack for Neovim's RPC (src/editor/msgpack.c): write, then read back. */
#include "test.h"
#include "msgpack.h"

void test_msgpack(void)
{
    MpBuf b = {0};
    mp_w_array(&b, 4);
    mp_w_int(&b, 0);
    mp_w_int(&b, -70000);
    mp_w_cstr(&b, "nvim_input");
    mp_w_map(&b, 2);
    mp_w_cstr(&b, "rgb");
    mp_w_bool(&b, true);
    mp_w_cstr(&b, "big");
    mp_w_int(&b, 5000000000LL);

    /* Incomplete input: wait for more. */
    MpMsg msg;
    CHECK_INT(mp_decode(b.data, b.len - 1, &msg), 0);

    CHECK_INT(mp_decode(b.data, b.len, &msg), b.len);
    CHECK_INT(msg.root.type, MP_ARRAY);
    CHECK_INT(msg.root.len, 4);
    CHECK_INT(mp_int(mp_at(&msg.root, 0)), 0);
    CHECK_INT(mp_int(mp_at(&msg.root, 1)), -70000);
    CHECK(mp_str_eq(mp_at(&msg.root, 2), "nvim_input"));
    const MpObj *map = mp_at(&msg.root, 3);
    CHECK_INT(map->type, MP_MAP);
    const MpObj *rgb = mp_map_get(map, "rgb");
    CHECK(rgb && rgb->type == MP_BOOL && rgb->v.b);
    CHECK_INT(mp_int(mp_map_get(map, "big")), 5000000000LL);
    CHECK(mp_map_get(map, "missing") == NULL);
    CHECK(mp_at(&msg.root, 4) == NULL);
    mp_msg_free(&msg);
    mp_buf_free(&b);

    /* 0xc1 is never used in MessagePack. */
    const char bad[] = {(char)0xc1};
    CHECK_INT(mp_decode(bad, 1, &msg), SIZE_MAX);
}
