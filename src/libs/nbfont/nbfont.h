/* nbfont.h -- unified font interface across font types (bitmap table / TTF).
 *
 * One face object hides the backend: the caller opens a resource file and
 * draws text without knowing whether it is an SCF1 bitmap table or a TrueType
 * file.  Entries are called by index; order is the ABI (toolchain/abi/nbfont.json).
 */
#ifndef NBFONT_H
#define NBFONT_H

#define NBFONT_API_MAJOR 1
#define NBFONT_API_MINOR 0

enum {
    NBFONT_FN_VERSION = 0,   /* unsigned version(void)                      */
    NBFONT_FN_BIND,          /* int bind(const nbfont_host *)               */
    NBFONT_FN_OPEN,          /* void *open(path, off, len, px, int *err)    */
    NBFONT_FN_CLOSE,         /* int close(void *face)                       */
    NBFONT_FN_METRICS,       /* int metrics(face, int *asc,*desc,*line)     */
    NBFONT_FN_MEASURE,       /* int measure(face, const char *utf8)         */
    NBFONT_FN_DRAW,          /* int draw(face, x, baseline, utf8, colour,
                                     const nbfont_fb *, int scale)             */
    NBFONT_FN_ERROR,         /* const char *error(void)                     */
    NBFONT_FN_COUNT
};

enum {
    NBFONT_OK = 0,
    NBFONT_E_STATE = 1,
    NBFONT_E_ARG = 2,
    NBFONT_E_MEM = 3,
    NBFONT_E_FONT = 4,
    NBFONT_E_PX = 5,
    NBFONT_E_HANDLE = 6,
    NBFONT_E_BACKEND = 7
};

/* The host provides memory, file access and (for the TTF backend) a way to
 * open another module.  Only alloc/free are mandatory; a bitmap face needs
 * open/read/seek/close; a TTF face also needs lib_open/lib_entry/lib_close. */
typedef struct nbfont_host {
    unsigned abi;
    void *(*alloc)(unsigned);
    void  (*free)(void *);
    void *(*open)(const char *path, const char *mode);
    int   (*read)(void *f, void *dst, int bytes);
    int   (*seek)(void *f, int off, int whence);
    void  (*close)(void *f);
    int   (*lib_open)(const char *name, unsigned required, const char *file,
                      void **out);
    void *(*lib_entry)(void *lib, int idx);
    void  (*lib_close)(void *lib);
} nbfont_host;

typedef struct nbfont_fb {
    unsigned *px;
    int w, h, stride;
} nbfont_fb;

unsigned nbfont_version(void);
int  nbfont_bind(const nbfont_host *h);
/* len = 文件字节数（调用方用 nb_size 取）。SCF1 点阵必须给；TTF 可给 0（走 windowed read）。 */
void *nbfont_open(const char *path, unsigned off, unsigned len, int px, int *err);
int  nbfont_close(void *face);
int  nbfont_metrics(void *face, int *asc, int *desc, int *line);
int  nbfont_measure(void *face, const char *utf8);
/* scale is in half-steps: 1 = 50%, 2 = 100%, 4 = 200%.  Bitmap faces support
 * all of them; TTF faces only 2 (the face is opened at its own px). */
int  nbfont_draw(void *face, int x, int baseline, const char *utf8,
                 unsigned colour, const nbfont_fb *fb, int scale);
const char *nbfont_error(void);

#endif
