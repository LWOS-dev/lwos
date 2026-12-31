#include "default_volume.h"
/* Exclusive framebuffer host for a synchronous CCP session on TTY0. */
#include "app.h"
#include "abi.h"
#include "resman.h"
#include "../resource/vgafont.h"

PVOID *lw_abi_base, *rm_base;
static TTY_SCREEN screen, previous;
static DWORD base, pitch, width, height;
static DWORD token, epoch;
static int managed;
static const LW_HID_SOURCE *input;

enum { CELL_W=8, CELL_H=16 };

static void glyph(DWORD x,DWORD y,BYTE ch,int cursor) {
    for (unsigned row=0;row<CELL_H;row++) {
        BYTE bits=g_8x16_font[CELL_H*ch+row];
        if (cursor && row>=CELL_H-2)bits=0xff;
        volatile DWORD *dest=(volatile DWORD *)(base+(y+row)*pitch+x*4);
        for (unsigned col=0;col<CELL_W;col++)
            dest[col]=(bits&(0x80>>col)) ? 0xffffff : 0;
    }
}
static int open_display(void) {
    base=lw_get_fb(); pitch=lw_get_fb_pitch();
    width=lw_get_fb_w(); height=lw_get_fb_h();
    if (!base || lw_get_fb_bpp()!=32 || width<CELL_W || height<CELL_H ||
        (QWORD)width*4>pitch || (QWORD)base+(QWORD)pitch*height>0x100000000ull ||
        lw_gfx_is_live() || lw_gfx_enter()) return RM_ERR_NOT_READY;
    for (unsigned y=0;y<height;y++) {
        volatile DWORD *line=(volatile DWORD *)(base+y*pitch);
        for (unsigned x=0;x<width;x++) line[x]=0;
    }
    return RM_OK;
}
static void render(void) {
    for (unsigned i=0;i<screen.capacity;i++) {
        WORD cell=screen.cells[i];
        if (previous.cells[i]==cell && i!=previous.cursor && i!=screen.cursor)
            continue;
        glyph((i%screen.cols)*CELL_W,(i/screen.cols)*CELL_H,(BYTE)cell,
              i==screen.cursor);
        previous.cells[i]=cell;
    }
    previous.cursor=screen.cursor;
}

static int present(void) {
    int rc=rm_tty->snapshot(token,&screen);
    if (!rc) {
        DWORD frame=managed ? rm_session->begin() : 1;
        if (!frame) return 0;
        if (frame!=epoch) {
            for (DWORD i=0;i<screen.capacity;i++) previous.cells[i]=~screen.cells[i];
            epoch=frame;
        }
        render();
        if (managed) rm_session->end(1);
    }
    return rc;
}

static int readkey(void) {
    if (present())return -1;
    for (;;) {
        int key;
        LW_HID_POSITION ignored;
        input->position(&ignored);
        while ((key=input->poll())!=VK_NONE) {
            if (key>=VK_LBUTTON)continue;
            if (key==VK_ESC)return -1;
            if (managed) return key;
            if (rm_tty->feed(token,key) || rm_tty->read(token,&key)!=1)return -1;
            return key;
        }
        input->wait();
        if (managed && present())return -1;
    }
}

static int put(BYTE ch,BYTE attr) {
    int rc=rm_tty->write(token,(PCSTR)&ch,1,attr);
    if (!rc && ch=='\n')rc=present();
    return rc;
}
static DWORD cursor(void) {
    return rm_tty->snapshot(token,&screen) ? 0 : screen.cursor;
}
static int move(DWORD x,DWORD y) {
    return rm_tty->move(token,x,y);
}
static LW_TTY_CONSOLE console={.readkey=readkey,.put=put,.cursor=cursor,.move=move};

static int shell(PCLW_ENV env) {
    PRM_IMAGE image;
    DWORD slot;
    PBLKDEV device=lw_default_device(&slot);
    int rc=lw_app_load_partition(device,slot,"/CCP.EXE",&image);
    if (rc)return rc;
    LW_ENV child={.version=LW_ENV_VERSION,.size=sizeof(LW_ENV),
        .abi=env->abi,.rm=env->rm,
        .vi={.size=sizeof(LW_VI),.mode=LW_VI_TTY,.tty_handle=token,.tty=&console}};
    int status=0;
    rc=rm_image_run(image,&child,&status);
    int unload=rm_image_unload(image);
    return rc ? rc : unload ? unload : status;
}

static int prepare_screen(PCLW_ENV env) {
    DWORD cols=width/CELL_W, rows=height/CELL_H;
    DWORD count=cols*rows;
    WORD *cells=rm_alloc(2*count*sizeof(WORD),0,0);
    if (!cells)return RM_ERR_MEMORY;
    screen=(TTY_SCREEN){0,cols,rows,count,cells};
    previous=(TTY_SCREEN){0,cols,rows,count,cells+count};
    console.cols=cols;
    console.rows=rows;
    int rc=rm_tty->resize(token,cols,rows);
    if (!rc)rc=rm_tty->clear(token,15);
    if (!rc)rc=rm_tty->snapshot(token,&previous);
    if (!rc)rc=shell(env);
    rm_free(cells);
    return rc;
}

__attribute__((section(".text.start")))
int lwp_main(PCLW_ENV env) {
    if (!env || !env->abi || !env->rm || env->version!=LW_ENV_VERSION)
        return RM_ERR_ABI;
    lw_abi_base=env->abi;
    rm_base=env->rm;
    if (!LW_HAS_HID() || !rm_version || rm_version()<4 || !rm_tty) return RM_ERR_ABI;
    input=lw_hid_get();
    if (!input || lw_gfx_is_live()) return RM_ERR_NOT_READY;
    managed=rm_version()>=6 && rm_session && rm_session->role()==SESSION_TTY;
    int rc=rm_tty->attach(managed ? 0 : TTY_LOCAL_INPUT,&token);
    if (rc) return rc;
    rc=open_display();
    if (!rc) {
        rc=prepare_screen(env);
        if (!managed) lw_gfx_exit();
    }
    rm_tty->detach(token);
    return rc;
}
