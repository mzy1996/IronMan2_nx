// Parches de este juego. Cada parche se agrega con evidencia (log/dump + desensamblado con
// tools/annotate.py) y su dirección del Mach-O.
#include "imports.h"
#include "log.h"
#include "macho.h"
#include "patch.h"
#include "port_config.h"

const import_entry patch_imports[] = {
    {"", 0, 0},
};
TABLE_END(patch)

void patch_init(void) {
    // Logo de Gameloft en el menú (QA 12/11/2026: el juego se cerraba). MenuBase::MyFSCommand atiende
    // "LaunchIGP" -> Game::SetRestoreIGP(1) y "LaunchGLLive" -> Game::SetGll(1), que abren el IGP / Gameloft
    // Live (UIWebView + servidores de gameloft.com ya muertos). Únicos llamadores: NOP a los dos bl.
    static const uint32_t nop = 0xe1a00000; // mov r0, r0
    if (macho_read_text(0x12e108) == 0xebfda913 && macho_read_text(0x12e134) == 0xebfda738) {
        macho_patch_text(0x12e108, &nop, 4);
        macho_patch_text(0x12e134, &nop, 4);
    } else {
        l_error("patch: MyFSCommand no coincide, IGP/GLLive sin parchear");
    }
    // Game::DoFrame (0x998f4): espera activa `while (now - last <= 24) now = CurrentTimeMillis();` -> 40 fps
    // fijos (PERF de la QA: 25,0 ms casi siempre). El delta medido se pasa a FrameUpdate, así que la lógica va
    // por tiempo y no por frame. Se baja el umbral a PORT_MIN_FRAME_MS - 1.
    uint32_t cmp = 0xe3550000 | (PORT_MIN_FRAME_MS - 1); // cmp r5, #imm
    if (macho_read_text(0x998f4) == 0xe3550018)
        macho_patch_text(0x998f4, &cmp, 4);
    else
        l_error("patch: DoFrame no coincide, límite de 40 fps sin tocar");

#ifdef NX_PORT
    // Bring-up (NX_PORT): el estado de logos (GS_LogoLoad) cuenta FRAMES: `this->[12]++` y a los 400
    // pasa a GSFlashMenu; a los 205 llama a Game::DoInitInLogo. En el interprete un frame cuesta
    // ~1.5 s, o sea ~11 minutos de splash. Se bajan los umbrales (20 / 10) para llegar al menú Flash.
    {
        static const struct {
            uint32_t vm, from, to;
        } fast[] = {
            {0x127ac, 0xe3530e19, 0xe3530014}, // UpdateState: cmp r3, #400 -> #20 (fin del splash)
            {0x127b8, 0xe35300cd, 0xe353000a}, // UpdateState: cmp r3, #205 -> #10 (DoInitInLogo)
            {0x128fc, 0xe35300c8, 0xe353000a}, // RenderState: cmp r3, #200 -> #10
            {0x12930, 0xe35000c8, 0xe350000a}, // RenderState: cmp r0, #200 -> #10
            {0x12938, 0xe3500e19, 0xe3500014}, // RenderState: cmp r0, #400 -> #20
        };
        int ok = 0;
        for (unsigned i = 0; i < sizeof(fast) / sizeof(fast[0]); i++) {
            if (macho_read_text(fast[i].vm) != fast[i].from) {
                l_error("patch: GS_LogoLoad 0x%X no coincide (0x%08X)", (unsigned)fast[i].vm,
                        (unsigned)macho_read_text(fast[i].vm));
                continue;
            }
            uint32_t to = fast[i].to;
            macho_patch_text(fast[i].vm, &to, 4);
            ok++;
        }
        if (ok)
            l_info("patch: GS_LogoLoad acelerado (%d/5), splash 400->20 frames", ok);
    }
#endif
}
