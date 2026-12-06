/*
 * libicu48.so - KitKat-blob compatibility for the high5-2goya CM12.1 ROM.
 *
 * The ROM ships the Marvell/Samsung audio HAL and its libxml2.so from a
 * KitKat build: libxml2 imports ICU 4.8 symbols (*_48) while Lollipop's
 * libicuuc exports ICU 53 (*_53), and audio.primary.mrvl.so imports
 * libcutils' list_* helpers that Lollipop made static inline.  This shim
 * forwards the former and implements the latter, so the HAL can load.
 */
#include <stdint.h>
typedef void UConverter;
typedef int UErrorCode;
typedef uint16_t UChar;
typedef int8_t UBool;
typedef void (*cb_t)(void);

UConverter *ucnv_open_53(const char *, UErrorCode *);
void ucnv_close_53(UConverter *);
void ucnv_convertEx_53(UConverter *, UConverter *, char **, const char *,
                       const char **, const char *, UChar *, UChar **,
                       UChar **, const UChar *, UBool, UBool, UErrorCode *);
void ucnv_setToUCallBack_53(UConverter *, cb_t, const void *, cb_t *,
                            const void **, UErrorCode *);
void ucnv_setFromUCallBack_53(UConverter *, cb_t, const void *, cb_t *,
                              const void **, UErrorCode *);
void UCNV_TO_U_CALLBACK_STOP_53(const void *, void *, const char *, int32_t,
                                int, UErrorCode *);
void UCNV_FROM_U_CALLBACK_STOP_53(const void *, void *, const UChar *,
                                  int32_t, int32_t, int, UErrorCode *);

UConverter *ucnv_open_48(const char *n, UErrorCode *e)
{ return ucnv_open_53(n, e); }
void ucnv_close_48(UConverter *c) { ucnv_close_53(c); }
void ucnv_convertEx_48(UConverter *t, UConverter *s, char **tg, const char *tl,
                       const char **sc, const char *sl, UChar *ps, UChar **pS,
                       UChar **pT, const UChar *pl, UBool r, UBool f,
                       UErrorCode *e)
{ ucnv_convertEx_53(t, s, tg, tl, sc, sl, ps, pS, pT, pl, r, f, e); }
void UCNV_TO_U_CALLBACK_STOP_48(const void *c, void *a, const char *u,
                                int32_t l, int r, UErrorCode *e)
{ UCNV_TO_U_CALLBACK_STOP_53(c, a, u, l, r, e); }
void UCNV_FROM_U_CALLBACK_STOP_48(const void *c, void *a, const UChar *u,
                                  int32_t l, int32_t cp, int r, UErrorCode *e)
{ UCNV_FROM_U_CALLBACK_STOP_53(c, a, u, l, cp, r, e); }

/* callbacks handed back to ICU must be the _53 ones */
static cb_t map(cb_t f)
{
    if (f == (cb_t)UCNV_TO_U_CALLBACK_STOP_48)
        return (cb_t)UCNV_TO_U_CALLBACK_STOP_53;
    if (f == (cb_t)UCNV_FROM_U_CALLBACK_STOP_48)
        return (cb_t)UCNV_FROM_U_CALLBACK_STOP_53;
    return f;
}
void ucnv_setToUCallBack_48(UConverter *c, cb_t n, const void *ctx, cb_t *o,
                            const void **octx, UErrorCode *e)
{ ucnv_setToUCallBack_53(c, map(n), ctx, o, octx, e); }
void ucnv_setFromUCallBack_48(UConverter *c, cb_t n, const void *ctx, cb_t *o,
                              const void **octx, UErrorCode *e)
{ ucnv_setFromUCallBack_53(c, map(n), ctx, o, octx, e); }

/* KitKat libcutils list.c */
struct listnode { struct listnode *next, *prev; };
void list_init(struct listnode *n) { n->next = n; n->prev = n; }
void list_add_tail(struct listnode *h, struct listnode *i)
{ i->next = h; i->prev = h->prev; h->prev->next = i; h->prev = i; }
void list_remove(struct listnode *i)
{ i->next->prev = i->prev; i->prev->next = i->next; }
