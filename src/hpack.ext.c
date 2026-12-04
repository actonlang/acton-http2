#include <stdint.h>

#include <nghttp2/nghttp2.h>

#define DEFAULT_MAX_BUFLEN 4096

void http2Q_hpackQ___ext_init__() {
}

// nghttp2 links the allocations of the deflater and the inflater together
// without a write barrier: the dynamic table's ring buffer, hash map and
// entries, and the inflater's header buffers. So they come from the kind
// that every collection rescans.
void *acton_malloc_cb(size_t size, void *mem_user_data) {
    //printf("acton_malloc_cb\n");
    return acton_malloc_rescanned(size);
}

// acton_malloc_rescanned returns cleared memory
void *acton_calloc_cb(size_t nmemb, size_t size, void *mem_user_data) {
    //printf("acton_calloc_cb\n");
    if (size != 0 && nmemb > SIZE_MAX / size)
        return NULL;
    return acton_malloc_rescanned(nmemb * size);
}

void acton_free_cb(void *ptr, void *mem_user_data) {
    //printf("acton_free_cb\n");
    acton_free(ptr);
}

// acton_realloc keeps the kind of an existing object, but allocates
// ordinary memory for NULL
void *acton_realloc_cb(void *ptr, size_t size, void *mem_user_data) {
    //printf("acton_realloc_cb\n");
    if (ptr == NULL)
        return acton_malloc_rescanned(size);
    return acton_realloc(ptr, size);
}

static struct B_MemoryError http2Q_hpackQ_allocation_failed_error =
    STATIC_EXCEPTION(B_MemoryError, "Unable to allocate the HPACK state");

// The deflater of self. __init__ makes it, and so does the first deflate
// after a restore from the database or deserialize, which leave the ?cptr
// None. A new deflater starts with an empty dynamic table, as a new
// connection does. The connection that the old table belonged to does not
// survive a restore either.
static nghttp2_hd_deflater *http2Q_hpackQ_Deflater_state(http2Q_hpackQ_Deflater self) {
    if (self->_deflater != NULL)
        return self->_deflater;
    nghttp2_mem *mem = acton_malloc(sizeof(nghttp2_mem));
    *mem = (nghttp2_mem){NULL, acton_malloc_cb, acton_free_cb,
                         acton_calloc_cb, acton_realloc_cb};
    nghttp2_hd_deflater *deflater = NULL;
    if (nghttp2_hd_deflate_new2(&deflater, DEFAULT_MAX_BUFLEN, mem) != 0)
        RAISE_EXC(&http2Q_hpackQ_allocation_failed_error);
    ACTON_STORE(self, self->_deflater, deflater);
    return deflater;
}

// The inflater of self, made by __init__ and by the first inflate after a
// restore, as the deflater is
static nghttp2_hd_inflater *http2Q_hpackQ_Inflater_state(http2Q_hpackQ_Inflater self) {
    if (self->_inflater != NULL)
        return self->_inflater;
    nghttp2_mem *mem = acton_malloc(sizeof(nghttp2_mem));
    *mem = (nghttp2_mem){NULL, acton_malloc_cb, acton_free_cb,
	                 acton_calloc_cb, acton_realloc_cb};
    nghttp2_hd_inflater *inflater = NULL;
    // On the GC heap like the deflater, so the collector frees the inflater
    // together with the Inflater object
    if (nghttp2_hd_inflate_new2(&inflater, mem) != 0)
        RAISE_EXC(&http2Q_hpackQ_allocation_failed_error);
    ACTON_STORE(self, self->_inflater, inflater);
    return inflater;
}

B_NoneType http2Q_hpackQ_DeflaterD__init_deflater (http2Q_hpackQ_Deflater self) {
    http2Q_hpackQ_Deflater_state(self);
    return B_None;
}

B_NoneType http2Q_hpackQ_InflaterD__init_inflater (http2Q_hpackQ_Inflater self) {
    http2Q_hpackQ_Inflater_state(self);
    return B_None;
}

B_bytes http2Q_hpackQ_DeflaterD_deflate(http2Q_hpackQ_Deflater self, B_dict headers) {
    nghttp2_hd_deflater *deflater = http2Q_hpackQ_Deflater_state(self);

    B_IteratorD_dict_items iter = $NEW(B_IteratorD_dict_items, headers);
    $WORD nxt;

    size_t numheaders = headers->numelements;

    nghttp2_nv *nvs = acton_calloc(numheaders, sizeof(nghttp2_nv));

    for (int i=0; i < numheaders; i++) {
        if (!iter->$class->__next__(iter, &nxt)) {
            numheaders = i;
            break;
        }
        B_tuple item = (B_tuple)nxt;
        B_value key = item->components[0];
        B_value value = item->components[1];
        if (value && key->$class->$class_id == STR_ID &&
            value->$class->$class_id == STR_ID) {
            nvs[i].name = (uint8_t*)fromB_str((B_str)key);
	    nvs[i].namelen = ((B_str)key)->nbytes;
            nvs[i].value = (uint8_t*)fromB_str((B_str)value);
	    nvs[i].valuelen = ((B_str)value)->nbytes;
	    // Just set to 0 for now, work out NO_INDEX flag later
	    nvs[i].flags = 0;
	}
	else {
            // break on encountering invalid header? TBD
	    numheaders = i;
	    break;
	}
    }

    // HTTP/2 requires all pseudo-headers (names starting with ':') to precede
    // regular headers. nghttp2 encodes the nv array in the order it is given
    // without reordering, and the array follows dict iteration order, so move any
    // pseudo-headers to the front (keeping their relative order) before encoding;
    // otherwise a caller that lists a regular header first yields a block that
    // strict decoders reject.
    int dst = 0;
    for (int i = 0; i < numheaders; i++) {
        if (nvs[i].namelen > 0 && nvs[i].name[0] == ':') {
            nghttp2_nv tmp = nvs[i];
            for (int k = i; k > dst; k--) {
                nvs[k] = nvs[k - 1];
            }
            nvs[dst] = tmp;
            dst++;
        }
    }

    size_t buflen = nghttp2_hd_deflate_bound(deflater, nvs, numheaders);

    uint8_t* buf = acton_malloc(buflen+1);

    nghttp2_ssize deflate_ret = nghttp2_hd_deflate_hd2(deflater, buf, buflen, nvs, numheaders);

    // HPACK output is binary and routinely contains NUL bytes, so it must be
    // returned with its actual length (nghttp2_hd_deflate_hd2 returns the number
    // of bytes written) rather than as a NUL-terminated C string, which would
    // truncate the header block at the first 0x00.
    int64_t out_len = (deflate_ret < 0) ? 0 : deflate_ret;

    acton_free(nvs);

    return actBytesFromCStringLength((char *)buf, out_len);
}

B_dict http2Q_hpackQ_InflaterD_inflate(http2Q_hpackQ_Inflater self, B_bytes compressed_headers) {
    nghttp2_hd_inflater *inflater = http2Q_hpackQ_Inflater_state(self);

    size_t inlen = (size_t)compressed_headers->nbytes;
    uint8_t *in = (uint8_t*)compressed_headers->str;

    nghttp2_ssize inflate_ret;
    nghttp2_nv nv_out;
    int inflate_flags;

    B_Hashable wit = (B_Hashable)B_HashableD_strG_witness;
    B_dict ret = $NEW(B_dict, wit, NULL, NULL);

    while (1) {
        inflate_ret = nghttp2_hd_inflate_hd3(inflater, &nv_out, &inflate_flags, in, inlen, 1);

	if (inflate_ret < 0) {
            // Need to handle these error cases more gracefully. Maybe an optional?
            break;
	}

	in += inflate_ret;
	inlen -= inflate_ret;

	if (inflate_flags & NGHTTP2_HD_INFLATE_EMIT) {
            B_str name = actStrFromCStringLengthCopy((const char *)nv_out.name, nv_out.namelen);
            B_str value = actStrFromCStringLengthCopy((const char *)nv_out.value, nv_out.valuelen);
            B_dictD_setitem(ret, name, value);
	}

	if (inflate_flags & NGHTTP2_HD_INFLATE_FINAL) {
            nghttp2_hd_inflate_end_headers(inflater);
            break;
	}

	if ((inflate_flags & NGHTTP2_HD_INFLATE_EMIT) == 0 &&
            inlen == 0) {
            break;
	}

    }

    return ret;
}
