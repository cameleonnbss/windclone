; =============================================================================
; Snake - Native Win32 GUI in x86-64 Assembly (NASM, Windows x64 ABI)
; Pure assembly, zero HTML/CSS/JS/CRT.
; Assemble: nasm -f win64 snake.asm -o snake.obj
; Link:     gcc snake.obj -o snake.exe -nostdlib -mwindows -lkernel32 -luser32 -lgdi32 -e main
; =============================================================================

bits 64
default rel

; Window & Message Constants
%define CS_VREDRAW          0x0001
%define CS_HREDRAW          0x0002
%define WS_OVERLAPPED       0x00000000
%define WS_CAPTION          0x00C00000
%define WS_SYSMENU          0x00080000
%define WS_MINIMIZEBOX      0x00020000
%define WS_VISIBLE          0x10000000
%define WS_GAME_STYLE       (WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_VISIBLE)
%define CW_USEDEFAULT       0x80000000

%define WM_CREATE           0x0001
%define WM_DESTROY          0x0002
%define WM_PAINT            0x000F
%define WM_ERASEBKGND       0x0014
%define WM_KEYDOWN          0x0100
%define WM_TIMER            0x0113
%define WM_LBUTTONDOWN      0x0201

%define IDI_APPLICATION     32512
%define IDC_ARROW           32512

; GDI Constants
%define TRANSPARENT         1
%define PS_SOLID            0
%define NULL_PEN            8
%define DT_LEFT             0x0000
%define DT_CENTER           0x0001
%define DT_RIGHT            0x0002
%define DT_VCENTER          0x0004
%define DT_SINGLELINE       0x0020
%define FW_NORMAL           400
%define FW_SEMIBOLD         600
%define FW_BOLD             700
%define DEFAULT_CHARSET     1
%define CLEARTYPE_QUALITY   5

; Colors (COLORREF = 0x00BBGGRR, matching web palette)
%define COL_BG              0x002A170F    ; #0f172a
%define COL_SURFACE         0x003B291E    ; #1e293b
%define COL_BOARD           0x0020110B    ; #0b1120
%define COL_GRID            0x00342218    ; subtle grid line
%define COL_BORDER          0x00554133    ; #334155
%define COL_TEXT            0x00FCFAF8    ; #f8fafc
%define COL_MUTED           0x00B8A394    ; #94a3b8
%define COL_HEAD            0x0080DE4A    ; #4ade80
%define COL_BODY            0x005EC522    ; #22c55e
%define COL_BTN_TEXT        0x00162E05    ; #052e16
%define COL_FOOD            0x005E3FF4    ; #f43f5e
%define COL_BADGE_BG        0x004A3528    ; badge / pill bg

; Virtual Key Codes
%define VK_RETURN           0x0D
%define VK_ESCAPE           0x1B
%define VK_SPACE            0x20
%define VK_LEFT             0x25
%define VK_UP               0x26
%define VK_RIGHT            0x27
%define VK_DOWN             0x28
%define VK_1                0x31
%define VK_2                0x32
%define VK_3                0x33
%define VK_A                0x41
%define VK_D                0x44
%define VK_P                0x50
%define VK_R                0x52
%define VK_S                0x53
%define VK_W                0x57

; Layout & Game Constants
%define CLIENT_W            520
%define CLIENT_H            616
%define BOARD_X             20
%define BOARD_Y             92
%define BOARD_SIZE          480
%define GRID_N              20
%define CELL_PX             24            ; 480 / 20
%define MAX_SNAKE           400
%define TIMER_ID            1

; Overlay Card & Button Hitboxes
%define CARD_X1             105
%define CARD_Y1             220
%define CARD_X2             415
%define CARD_Y2             444

%define SPD_Y1              326
%define SPD_Y2              354
%define SPD_CHILL_X1        180
%define SPD_CHILL_X2        234
%define SPD_NORM_X1         242
%define SPD_NORM_X2         306
%define SPD_FAST_X1         314
%define SPD_FAST_X2         368

%define BTN_X1              175
%define BTN_Y1              374
%define BTN_X2              345
%define BTN_Y2              416

%define DIR_UP              0
%define DIR_RIGHT           1
%define DIR_DOWN            2
%define DIR_LEFT            3

%define STATE_IDLE          0
%define STATE_RUNNING       1
%define STATE_PAUSED        2
%define STATE_GAMEOVER      3
%define STATE_WIN           4

; Win32 Imports
extern GetModuleHandleA
extern GetTickCount64
extern ExitProcess

extern LoadIconA
extern LoadCursorA
extern RegisterClassExA
extern AdjustWindowRectEx
extern CreateWindowExA
extern GetMessageA
extern TranslateMessage
extern DispatchMessageA
extern DefWindowProcA
extern PostQuitMessage
extern InvalidateRect
extern BeginPaint
extern EndPaint
extern FillRect
extern DrawTextA
extern SetTimer
extern KillTimer

extern CreateSolidBrush
extern CreatePen
extern GetStockObject
extern SelectObject
extern DeleteObject
extern CreateCompatibleDC
extern CreateCompatibleBitmap
extern DeleteDC
extern BitBlt
extern SetBkMode
extern SetTextColor
extern RoundRect
extern Ellipse
extern MoveToEx
extern LineTo
extern CreateFontA

section .data
    class_name      db "SnakeAsmWndClass", 0
    window_title    db "Snake", 0
    font_name       db "Segoe UI", 0

    str_snake       db "SNAKE", 0
    str_score_lbl   db "SCORE", 0
    str_best_lbl    db "BEST", 0

    str_idle_t      db "Ready to Play", 0
    str_idle_s      db "Use Arrow keys or WASD to move", 0
    str_pause_t     db "Paused", 0
    str_pause_s     db "Press Space or click Resume", 0
    str_over_t      db "Game Over", 0
    str_win_t       db "You Win!", 0
    str_final_pfx   db "Final score: ", 0

    str_speed_lbl   db "Speed:", 0
    str_chill       db "Chill", 0
    str_normal      db "Normal", 0
    str_fast        db "Fast", 0

    str_btn_start   db "Start Game", 0
    str_btn_resume  db "Resume", 0
    str_btn_again   db "Play Again", 0

    str_kbd_space   db "Space", 0
    str_pause_hint  db "Pause", 0
    str_kbd_r       db "R", 0
    str_rst_hint    db "Restart", 0

    dir_dx          dd 0, 1, 0, -1
    dir_dy          dd -1, 0, 1, 0
    speed_presets   dd 140, 105, 75

section .bss
    hInstance       resq 1
    hWnd            resq 1
    rng_state       resq 1

    ; Cached GDI objects
    br_bg           resq 1
    br_surface      resq 1
    br_board        resq 1
    br_head         resq 1
    br_body         resq 1
    br_food         resq 1
    br_badge        resq 1
    pen_border      resq 1
    pen_grid        resq 1
    pen_accent      resq 1
    pen_null        resq 1
    font_title      resq 1
    font_score      resq 1
    font_label      resq 1
    font_body       resq 1
    font_overlay    resq 1
    font_btn        resq 1

    ; Game state
    snake_x         resd MAX_SNAKE
    snake_y         resd MAX_SNAKE
    snake_len       resd 1
    cur_dir         resd 1
    dir_queue       resd 2
    dir_q_len       resd 1
    food_x          resd 1
    food_y          resd 1
    score           resd 1
    high_score      resd 1
    game_state      resd 1
    speed_idx       resd 1          ; 0 = Chill (140), 1 = Normal (105), 2 = Fast (75)
    base_tick_ms    resd 1
    tick_ms         resd 1

    ; Buffers
    wndclass        resb 80
    msg_buf         resb 48
    ps_buf          resb 72
    rc_buf          resb 16
    txt_buf         resb 48

section .text
global main

; -----------------------------------------------------------------------------
; main()
; -----------------------------------------------------------------------------
main:
    sub rsp, 104

    call GetTickCount64
    or rax, 1
    mov [rng_state], rax

    mov dword [high_score], 0
    mov dword [speed_idx], 1
    mov dword [base_tick_ms], 105
    call reset_game
    mov dword [game_state], STATE_IDLE

    xor ecx, ecx
    call GetModuleHandleA
    mov [hInstance], rax

    lea rdi, [wndclass]
    xor eax, eax
    mov ecx, 10
    rep stosq

    mov dword [wndclass + 0], 80
    mov dword [wndclass + 4], CS_HREDRAW | CS_VREDRAW
    lea rax, [WndProc]
    mov [wndclass + 8], rax
    mov rax, [hInstance]
    mov [wndclass + 24], rax

    xor ecx, ecx
    mov edx, IDI_APPLICATION
    call LoadIconA
    mov [wndclass + 32], rax

    xor ecx, ecx
    mov edx, IDC_ARROW
    call LoadCursorA
    mov [wndclass + 40], rax

    lea rax, [class_name]
    mov [wndclass + 64], rax

    lea rcx, [wndclass]
    call RegisterClassExA

    mov dword [rc_buf + 0], 0
    mov dword [rc_buf + 4], 0
    mov dword [rc_buf + 8], CLIENT_W
    mov dword [rc_buf + 12], CLIENT_H
    lea rcx, [rc_buf]
    mov edx, WS_GAME_STYLE
    xor r8d, r8d
    xor r9d, r9d
    call AdjustWindowRectEx

    mov eax, [rc_buf + 8]
    sub eax, [rc_buf + 0]
    mov r10d, [rc_buf + 12]
    sub r10d, [rc_buf + 4]

    xor ecx, ecx
    lea rdx, [class_name]
    lea r8, [window_title]
    mov r9d, WS_GAME_STYLE
    mov dword [rsp + 32], CW_USEDEFAULT
    mov dword [rsp + 40], CW_USEDEFAULT
    mov [rsp + 48], eax
    mov [rsp + 56], r10d
    mov qword [rsp + 64], 0
    mov qword [rsp + 72], 0
    mov rax, [hInstance]
    mov [rsp + 80], rax
    mov qword [rsp + 88], 0
    call CreateWindowExA
    mov [hWnd], rax
    test rax, rax
    jz .exit

.msg_loop:
    lea rcx, [msg_buf]
    xor edx, edx
    xor r8d, r8d
    xor r9d, r9d
    call GetMessageA
    test eax, eax
    jle .exit

    lea rcx, [msg_buf]
    call TranslateMessage
    lea rcx, [msg_buf]
    call DispatchMessageA
    jmp .msg_loop

.exit:
    xor ecx, ecx
    call ExitProcess

; -----------------------------------------------------------------------------
; make_font(ecx = height, edx = weight) -> rax = HFONT
; -----------------------------------------------------------------------------
make_font:
    sub rsp, 120
    mov [rsp + 32], edx
    mov qword [rsp + 40], 0
    mov qword [rsp + 48], 0
    mov qword [rsp + 56], 0
    mov qword [rsp + 64], DEFAULT_CHARSET
    mov qword [rsp + 72], 0
    mov qword [rsp + 80], 0
    mov qword [rsp + 88], CLEARTYPE_QUALITY
    mov qword [rsp + 96], 0
    lea rax, [font_name]
    mov [rsp + 104], rax
    xor edx, edx
    xor r8d, r8d
    xor r9d, r9d
    call CreateFontA
    add rsp, 120
    ret

; -----------------------------------------------------------------------------
; init_gdi()
; -----------------------------------------------------------------------------
init_gdi:
    sub rsp, 40
    mov ecx, COL_BG
    call CreateSolidBrush
    mov [br_bg], rax

    mov ecx, COL_SURFACE
    call CreateSolidBrush
    mov [br_surface], rax

    mov ecx, COL_BOARD
    call CreateSolidBrush
    mov [br_board], rax

    mov ecx, COL_HEAD
    call CreateSolidBrush
    mov [br_head], rax

    mov ecx, COL_BODY
    call CreateSolidBrush
    mov [br_body], rax

    mov ecx, COL_FOOD
    call CreateSolidBrush
    mov [br_food], rax

    mov ecx, COL_BADGE_BG
    call CreateSolidBrush
    mov [br_badge], rax

    mov ecx, PS_SOLID
    mov edx, 1
    mov r8d, COL_BORDER
    call CreatePen
    mov [pen_border], rax

    mov ecx, PS_SOLID
    mov edx, 1
    mov r8d, COL_GRID
    call CreatePen
    mov [pen_grid], rax

    mov ecx, PS_SOLID
    mov edx, 1
    mov r8d, COL_BODY
    call CreatePen
    mov [pen_accent], rax

    mov ecx, NULL_PEN
    call GetStockObject
    mov [pen_null], rax

    mov ecx, -22
    mov edx, FW_BOLD
    call make_font
    mov [font_title], rax

    mov ecx, -20
    mov edx, FW_BOLD
    call make_font
    mov [font_score], rax

    mov ecx, -12
    mov edx, FW_SEMIBOLD
    call make_font
    mov [font_label], rax

    mov ecx, -14
    mov edx, FW_NORMAL
    call make_font
    mov [font_body], rax

    mov ecx, -22
    mov edx, FW_BOLD
    call make_font
    mov [font_overlay], rax

    mov ecx, -16
    mov edx, FW_BOLD
    call make_font
    mov [font_btn], rax

    add rsp, 40
    ret

; -----------------------------------------------------------------------------
; WndProc(rcx=hwnd, edx=msg, r8=wParam, r9=lParam)
; -----------------------------------------------------------------------------
WndProc:
    cmp edx, WM_CREATE
    je .on_create
    cmp edx, WM_ERASEBKGND
    je .on_erase
    cmp edx, WM_PAINT
    je .on_paint
    cmp edx, WM_TIMER
    je .on_timer
    cmp edx, WM_KEYDOWN
    je .on_keydown
    cmp edx, WM_LBUTTONDOWN
    je .on_lbuttondown
    cmp edx, WM_DESTROY
    je .on_destroy
    jmp DefWindowProcA

.on_create:
    sub rsp, 40
    call init_gdi
    add rsp, 40
    xor eax, eax
    ret

.on_erase:
    mov eax, 1
    ret

.on_paint:
    sub rsp, 40
    mov [hWnd], rcx
    lea rdx, [ps_buf]
    call BeginPaint
    mov rcx, rax
    call draw_scene
    mov rcx, [hWnd]
    lea rdx, [ps_buf]
    call EndPaint
    add rsp, 40
    xor eax, eax
    ret

.on_timer:
    sub rsp, 40
    cmp dword [game_state], STATE_RUNNING
    jne .timer_done
    call step_game
    mov rcx, [hWnd]
    xor edx, edx
    xor r8d, r8d
    call InvalidateRect
.timer_done:
    add rsp, 40
    xor eax, eax
    ret

.on_keydown:
    sub rsp, 40
    mov eax, r8d
    call handle_key
    mov rcx, [hWnd]
    xor edx, edx
    xor r8d, r8d
    call InvalidateRect
    add rsp, 40
    xor eax, eax
    ret

.on_lbuttondown:
    sub rsp, 40
    mov eax, r9d
    and eax, 0xFFFF                 ; x = LOWORD(lParam)
    mov edx, r9d
    shr edx, 16                     ; y = HIWORD(lParam)
    call handle_click
    mov rcx, [hWnd]
    xor edx, edx
    xor r8d, r8d
    call InvalidateRect
    add rsp, 40
    xor eax, eax
    ret

.on_destroy:
    sub rsp, 40
    mov rcx, [hWnd]
    mov edx, TIMER_ID
    call KillTimer
    xor ecx, ecx
    call PostQuitMessage
    add rsp, 40
    xor eax, eax
    ret

; -----------------------------------------------------------------------------
; set_speed(ecx = index 0..2)
; -----------------------------------------------------------------------------
set_speed:
    mov [speed_idx], ecx
    lea rdx, [speed_presets]
    mov eax, [rdx + rcx*4]
    mov [base_tick_ms], eax
    mov [tick_ms], eax
    ret

; -----------------------------------------------------------------------------
; handle_click(eax = x, edx = y)
; -----------------------------------------------------------------------------
handle_click:
    sub rsp, 40
    cmp dword [game_state], STATE_RUNNING
    je .done

    ; Check Start/Resume/Play Again button
    cmp eax, BTN_X1
    jl .chk_speed
    cmp eax, BTN_X2
    jg .chk_speed
    cmp edx, BTN_Y1
    jl .chk_speed
    cmp edx, BTN_Y2
    jg .chk_speed

    cmp dword [game_state], STATE_PAUSED
    jne .do_start
    mov dword [game_state], STATE_RUNNING
    jmp .done
.do_start:
    call start_game
    jmp .done

.chk_speed:
    cmp edx, SPD_Y1
    jl .done
    cmp edx, SPD_Y2
    jg .done

    cmp eax, SPD_CHILL_X1
    jl .done
    cmp eax, SPD_CHILL_X2
    jg .chk_norm
    xor ecx, ecx
    call set_speed
    jmp .done

.chk_norm:
    cmp eax, SPD_NORM_X1
    jl .done
    cmp eax, SPD_NORM_X2
    jg .chk_fast
    mov ecx, 1
    call set_speed
    jmp .done

.chk_fast:
    cmp eax, SPD_FAST_X1
    jl .done
    cmp eax, SPD_FAST_X2
    jg .done
    mov ecx, 2
    call set_speed

.done:
    add rsp, 40
    ret

; -----------------------------------------------------------------------------
; start_game()
; -----------------------------------------------------------------------------
start_game:
    sub rsp, 40
    call reset_game
    mov dword [game_state], STATE_RUNNING
    mov rcx, [hWnd]
    mov edx, TIMER_ID
    mov r8d, [tick_ms]
    xor r9d, r9d
    call SetTimer
    add rsp, 40
    ret

; -----------------------------------------------------------------------------
; handle_key(eax = vk)
; -----------------------------------------------------------------------------
handle_key:
    sub rsp, 40
    cmp eax, VK_ESCAPE
    jne .chk_r
    mov rcx, [hWnd]
    mov edx, TIMER_ID
    call KillTimer
    xor ecx, ecx
    call PostQuitMessage
    jmp .done

.chk_r:
    cmp eax, VK_R
    jne .chk_1
    call start_game
    jmp .done

.chk_1:
    cmp eax, VK_1
    jne .chk_2
    cmp dword [game_state], STATE_RUNNING
    je .done
    xor ecx, ecx
    call set_speed
    jmp .done
.chk_2:
    cmp eax, VK_2
    jne .chk_3
    cmp dword [game_state], STATE_RUNNING
    je .done
    mov ecx, 1
    call set_speed
    jmp .done
.chk_3:
    cmp eax, VK_3
    jne .chk_space
    cmp dword [game_state], STATE_RUNNING
    je .done
    mov ecx, 2
    call set_speed
    jmp .done

.chk_space:
    cmp eax, VK_SPACE
    je .toggle_pause
    cmp eax, VK_P
    je .toggle_pause
    cmp eax, VK_RETURN
    je .toggle_pause
    jmp .chk_dir

.toggle_pause:
    mov ecx, [game_state]
    cmp ecx, STATE_IDLE
    je .do_start
    cmp ecx, STATE_GAMEOVER
    je .do_start
    cmp ecx, STATE_WIN
    je .do_start
    cmp ecx, STATE_RUNNING
    jne .do_resume
    mov dword [game_state], STATE_PAUSED
    jmp .done
.do_resume:
    mov dword [game_state], STATE_RUNNING
    jmp .done
.do_start:
    call start_game
    jmp .done

.chk_dir:
    cmp dword [game_state], STATE_IDLE
    jne .chk_running_dir
    cmp eax, VK_UP
    je .start_first
    cmp eax, VK_W
    je .start_first
    cmp eax, VK_RIGHT
    je .start_first
    cmp eax, VK_D
    je .start_first
    cmp eax, VK_DOWN
    je .start_first
    cmp eax, VK_S
    je .start_first
    cmp eax, VK_LEFT
    je .start_first
    cmp eax, VK_A
    je .start_first
    jmp .done
.start_first:
    mov [rsp + 32], rax
    call start_game
    mov rax, [rsp + 32]

.chk_running_dir:
    cmp dword [game_state], STATE_RUNNING
    jne .done

    cmp eax, VK_UP
    je .k_up
    cmp eax, VK_W
    je .k_up
    cmp eax, VK_RIGHT
    je .k_right
    cmp eax, VK_D
    je .k_right
    cmp eax, VK_DOWN
    je .k_down
    cmp eax, VK_S
    je .k_down
    cmp eax, VK_LEFT
    je .k_left
    cmp eax, VK_A
    je .k_left
    jmp .done

.k_up:
    mov ecx, DIR_UP
    call queue_dir
    jmp .done
.k_right:
    mov ecx, DIR_RIGHT
    call queue_dir
    jmp .done
.k_down:
    mov ecx, DIR_DOWN
    call queue_dir
    jmp .done
.k_left:
    mov ecx, DIR_LEFT
    call queue_dir

.done:
    add rsp, 40
    ret

; -----------------------------------------------------------------------------
; reset_game()
; -----------------------------------------------------------------------------
reset_game:
    sub rsp, 40
    mov dword [snake_len], 3
    mov dword [cur_dir], DIR_RIGHT
    mov dword [dir_q_len], 0
    mov dword [score], 0
    mov eax, [base_tick_ms]
    mov [tick_ms], eax

    lea rcx, [snake_x]
    lea rdx, [snake_y]
    mov dword [rcx + 0], 10
    mov dword [rdx + 0], 10
    mov dword [rcx + 4], 9
    mov dword [rdx + 4], 10
    mov dword [rcx + 8], 8
    mov dword [rdx + 8], 10

    call spawn_food
    add rsp, 40
    ret

; -----------------------------------------------------------------------------
; next_rand() -> eax
; -----------------------------------------------------------------------------
next_rand:
    mov rax, [rng_state]
    mov rcx, rax
    shr rcx, 12
    xor rax, rcx
    mov rcx, rax
    shl rcx, 25
    xor rax, rcx
    mov rcx, rax
    shr rcx, 27
    xor rax, rcx
    mov [rng_state], rax
    shr rax, 32
    ret

; -----------------------------------------------------------------------------
; spawn_food()
; -----------------------------------------------------------------------------
spawn_food:
    sub rsp, 40
    mov eax, [snake_len]
    cmp eax, MAX_SNAKE
    jl .try_rand
    mov dword [game_state], STATE_WIN
    add rsp, 40
    ret

.try_rand:
    call next_rand
    xor edx, edx
    mov ecx, GRID_N
    div ecx
    mov r8d, edx

    call next_rand
    xor edx, edx
    mov ecx, GRID_N
    div ecx
    mov r9d, edx

    xor r10d, r10d
    mov r11d, [snake_len]
    lea rcx, [snake_x]
    lea rdx, [snake_y]
.chk:
    cmp r10d, r11d
    jge .ok
    cmp [rcx + r10*4], r8d
    jne .nxt
    cmp [rdx + r10*4], r9d
    je .try_rand
.nxt:
    inc r10d
    jmp .chk

.ok:
    mov [food_x], r8d
    mov [food_y], r9d
    add rsp, 40
    ret

; -----------------------------------------------------------------------------
; queue_dir(ecx = new_dir)
; -----------------------------------------------------------------------------
queue_dir:
    mov eax, [dir_q_len]
    cmp eax, 2
    jge .done
    test eax, eax
    jz .use_cur
    lea rdx, [dir_queue]
    mov r8d, [rdx + rax*4 - 4]
    jmp .chk
.use_cur:
    mov r8d, [cur_dir]
.chk:
    cmp ecx, r8d
    je .done
    mov r9d, ecx
    sub r9d, r8d
    cmp r9d, 2
    je .done
    cmp r9d, -2
    je .done
    lea rdx, [dir_queue]
    mov [rdx + rax*4], ecx
    inc dword [dir_q_len]
.done:
    ret

; -----------------------------------------------------------------------------
; step_game()
; -----------------------------------------------------------------------------
step_game:
    sub rsp, 40
    mov eax, [dir_q_len]
    test eax, eax
    jz .move
    mov ecx, [dir_queue]
    mov [cur_dir], ecx
    mov edx, [dir_queue + 4]
    mov [dir_queue], edx
    dec dword [dir_q_len]

.move:
    mov eax, [cur_dir]
    lea rcx, [dir_dx]
    lea rdx, [dir_dy]
    mov r8d, [snake_x]
    add r8d, [rcx + rax*4]
    mov r9d, [snake_y]
    add r9d, [rdx + rax*4]

    cmp r8d, 0
    jl .over
    cmp r8d, GRID_N
    jge .over
    cmp r9d, 0
    jl .over
    cmp r9d, GRID_N
    jge .over

    xor r10d, r10d
    cmp r8d, [food_x]
    jne .chk_self
    cmp r9d, [food_y]
    jne .chk_self
    mov r10d, 1

.chk_self:
    mov r11d, [snake_len]
    test r10d, r10d
    jnz .self_all
    dec r11d
.self_all:
    xor ecx, ecx
    lea rdx, [snake_x]
    lea rax, [snake_y]
.self_loop:
    cmp ecx, r11d
    jge .shift
    cmp [rdx + rcx*4], r8d
    jne .self_next
    cmp [rax + rcx*4], r9d
    je .over
.self_next:
    inc ecx
    jmp .self_loop

.shift:
    mov ecx, [snake_len]
    test r10d, r10d
    jnz .shift_loop
    dec ecx
.shift_loop:
    test ecx, ecx
    jle .place_head
    mov r11d, [rdx + rcx*4 - 4]
    mov [rdx + rcx*4], r11d
    mov r11d, [rax + rcx*4 - 4]
    mov [rax + rcx*4], r11d
    dec ecx
    jmp .shift_loop

.place_head:
    mov [rdx], r8d
    mov [rax], r9d
    test r10d, r10d
    jz .done

    inc dword [snake_len]
    inc dword [score]
    mov eax, [score]
    cmp eax, [high_score]
    jle .upd_speed
    mov [high_score], eax

.upd_speed:
    mov eax, [score]
    shr eax, 2
    imul eax, eax, 4
    mov ecx, [base_tick_ms]
    sub ecx, eax
    cmp ecx, 50
    jge .set_t
    mov ecx, 50
.set_t:
    cmp ecx, [tick_ms]
    je .spawn
    mov [tick_ms], ecx
    mov rcx, [hWnd]
    mov edx, TIMER_ID
    mov r8d, [tick_ms]
    xor r9d, r9d
    call SetTimer

.spawn:
    call spawn_food
    jmp .done

.over:
    mov dword [game_state], STATE_GAMEOVER
    mov rcx, [hWnd]
    mov edx, TIMER_ID
    call KillTimer

.done:
    add rsp, 40
    ret

; -----------------------------------------------------------------------------
; int_to_str(eax = value, rdi = dst) -> rdi = end
; -----------------------------------------------------------------------------
int_to_str:
    test eax, eax
    jnz .conv
    mov byte [rdi], '0'
    inc rdi
    mov byte [rdi], 0
    ret
.conv:
    xor ecx, ecx
    mov r8d, 10
.div_loop:
    xor edx, edx
    div r8d
    add dl, '0'
    push rdx
    inc ecx
    test eax, eax
    jnz .div_loop
.pop_loop:
    pop rdx
    mov [rdi], dl
    inc rdi
    dec ecx
    jnz .pop_loop
    mov byte [rdi], 0
    ret

; -----------------------------------------------------------------------------
; draw_text(r12 = hdc, rcx = text, edx = x1, r8d = y1, r9d = x2,
;           stack+32 = y2, stack+40 = format, stack+48 = color, stack+56 = font)
; -----------------------------------------------------------------------------
draw_text:
    push rbp
    mov rbp, rsp
    sub rsp, 48

    mov [rc_buf + 0], edx
    mov [rc_buf + 4], r8d
    mov [rc_buf + 8], r9d
    mov eax, [rbp + 16 + 32]
    mov [rc_buf + 12], eax

    mov [rbp - 8], rcx
    mov rcx, r12
    mov rdx, [rbp + 16 + 56]
    call SelectObject

    mov rcx, r12
    mov edx, [rbp + 16 + 48]
    call SetTextColor

    mov rcx, r12
    mov rdx, [rbp - 8]
    mov r8d, -1
    lea r9, [rc_buf]
    mov eax, [rbp + 16 + 40]
    mov [rsp + 32], eax
    call DrawTextA

    add rsp, 48
    pop rbp
    ret

; -----------------------------------------------------------------------------
; draw_scene(rcx = hdc)
; -----------------------------------------------------------------------------
draw_scene:
    push rbx
    push rbp
    push rdi
    push rsi
    push r12
    push r13
    push r14
    sub rsp, 80

    mov r13, rcx

    mov rcx, r13
    call CreateCompatibleDC
    mov r12, rax

    mov rcx, r13
    mov edx, CLIENT_W
    mov r8d, CLIENT_H
    call CreateCompatibleBitmap
    mov r14, rax

    mov rcx, r12
    mov rdx, r14
    call SelectObject
    mov rbx, rax

    mov rcx, r12
    mov edx, TRANSPARENT
    call SetBkMode

    ; 1. Background (#0f172a)
    mov dword [rc_buf + 0], 0
    mov dword [rc_buf + 4], 0
    mov dword [rc_buf + 8], CLIENT_W
    mov dword [rc_buf + 12], CLIENT_H
    mov rcx, r12
    lea rdx, [rc_buf]
    mov r8, [br_bg]
    call FillRect

    ; 2. HUD card
    mov rcx, r12
    mov rdx, [br_surface]
    call SelectObject
    mov rcx, r12
    mov rdx, [pen_border]
    call SelectObject

    mov rcx, r12
    mov edx, 20
    mov r8d, 16
    mov r9d, 500
    mov dword [rsp + 32], 76
    mov dword [rsp + 40], 14
    mov dword [rsp + 48], 14
    call RoundRect

    lea rcx, [str_snake]
    mov edx, 36
    mov r8d, 16
    mov r9d, 170
    mov dword [rsp + 32], 76
    mov dword [rsp + 40], DT_LEFT | DT_VCENTER | DT_SINGLELINE
    mov dword [rsp + 48], COL_BODY
    mov rax, [font_title]
    mov [rsp + 56], rax
    call draw_text

    ; Speed badge pill
    mov rcx, r12
    mov rdx, [br_badge]
    call SelectObject
    mov rcx, r12
    mov rdx, [pen_null]
    call SelectObject
    mov rcx, r12
    mov edx, 128
    mov r8d, 34
    mov r9d, 176
    mov dword [rsp + 32], 58
    mov dword [rsp + 40], 8
    mov dword [rsp + 48], 8
    call RoundRect

    mov eax, [base_tick_ms]
    imul eax, eax, 10
    xor edx, edx
    div dword [tick_ms]
    xor edx, edx
    mov ecx, 10
    div ecx
    add al, '0'
    mov [txt_buf + 0], al
    mov byte [txt_buf + 1], '.'
    add dl, '0'
    mov [txt_buf + 2], dl
    mov byte [txt_buf + 3], 'x'
    mov byte [txt_buf + 4], 0

    lea rcx, [txt_buf]
    mov edx, 128
    mov r8d, 34
    mov r9d, 176
    mov dword [rsp + 32], 58
    mov dword [rsp + 40], DT_CENTER | DT_VCENTER | DT_SINGLELINE
    mov dword [rsp + 48], COL_MUTED
    mov rax, [font_label]
    mov [rsp + 56], rax
    call draw_text

    ; SCORE & BEST
    lea rcx, [str_score_lbl]
    mov edx, 320
    mov r8d, 22
    mov r9d, 400
    mov dword [rsp + 32], 38
    mov dword [rsp + 40], DT_RIGHT | DT_SINGLELINE
    mov dword [rsp + 48], COL_MUTED
    mov rax, [font_label]
    mov [rsp + 56], rax
    call draw_text

    mov eax, [score]
    lea rdi, [txt_buf]
    call int_to_str
    lea rcx, [txt_buf]
    mov edx, 320
    mov r8d, 38
    mov r9d, 400
    mov dword [rsp + 32], 68
    mov dword [rsp + 40], DT_RIGHT | DT_SINGLELINE
    mov dword [rsp + 48], COL_TEXT
    mov rax, [font_score]
    mov [rsp + 56], rax
    call draw_text

    lea rcx, [str_best_lbl]
    mov edx, 412
    mov r8d, 22
    mov r9d, 484
    mov dword [rsp + 32], 38
    mov dword [rsp + 40], DT_RIGHT | DT_SINGLELINE
    mov dword [rsp + 48], COL_MUTED
    mov rax, [font_label]
    mov [rsp + 56], rax
    call draw_text

    mov eax, [high_score]
    lea rdi, [txt_buf]
    call int_to_str
    lea rcx, [txt_buf]
    mov edx, 412
    mov r8d, 38
    mov r9d, 484
    mov dword [rsp + 32], 68
    mov dword [rsp + 40], DT_RIGHT | DT_SINGLELINE
    mov dword [rsp + 48], COL_TEXT
    mov rax, [font_score]
    mov [rsp + 56], rax
    call draw_text

    ; 3. Board background + border
    mov rcx, r12
    mov rdx, [br_board]
    call SelectObject
    mov rcx, r12
    mov rdx, [pen_border]
    call SelectObject

    mov rcx, r12
    mov edx, BOARD_X - 1
    mov r8d, BOARD_Y - 1
    mov r9d, BOARD_X + BOARD_SIZE + 1
    mov dword [rsp + 32], BOARD_Y + BOARD_SIZE + 1
    mov dword [rsp + 40], 14
    mov dword [rsp + 48], 14
    call RoundRect

    ; Grid lines
    mov rcx, r12
    mov rdx, [pen_grid]
    call SelectObject

    mov esi, 1
.grid_loop:
    cmp esi, GRID_N
    jge .draw_food

    mov eax, esi
    imul eax, eax, CELL_PX
    add eax, BOARD_X
    mov edi, eax

    mov rcx, r12
    mov edx, edi
    mov r8d, BOARD_Y
    xor r9d, r9d
    call MoveToEx
    mov rcx, r12
    mov edx, edi
    mov r8d, BOARD_Y + BOARD_SIZE
    call LineTo

    mov eax, esi
    imul eax, eax, CELL_PX
    add eax, BOARD_Y
    mov edi, eax

    mov rcx, r12
    mov edx, BOARD_X
    mov r8d, edi
    xor r9d, r9d
    call MoveToEx
    mov rcx, r12
    mov edx, BOARD_X + BOARD_SIZE
    mov r8d, edi
    call LineTo

    inc esi
    jmp .grid_loop

.draw_food:
    mov rcx, r12
    mov rdx, [pen_null]
    call SelectObject
    mov rcx, r12
    mov rdx, [br_food]
    call SelectObject

    mov eax, [food_x]
    imul eax, eax, CELL_PX
    add eax, BOARD_X + 4
    mov edx, [food_y]
    imul edx, edx, CELL_PX
    add edx, BOARD_Y + 4

    mov rcx, r12
    mov r8d, edx
    mov r9d, eax
    add r9d, CELL_PX - 8
    mov [rsp + 32], edx
    add dword [rsp + 32], CELL_PX - 8
    mov edx, eax
    call Ellipse

    ; 4. Snake segments
    mov esi, [snake_len]
    dec esi
.snake_draw_loop:
    cmp esi, 0
    jl .draw_overlay

    mov rcx, r12
    test esi, esi
    jnz .use_body_br
    mov rdx, [br_head]
    jmp .sel_seg_br
.use_body_br:
    mov rdx, [br_body]
.sel_seg_br:
    call SelectObject

    mov edi, 3
    test esi, esi
    jnz .seg_coords
    mov edi, 2
.seg_coords:
    lea rcx, [snake_x]
    mov eax, [rcx + rsi*4]
    imul eax, eax, CELL_PX
    add eax, BOARD_X
    add eax, edi

    lea rcx, [snake_y]
    mov edx, [rcx + rsi*4]
    imul edx, edx, CELL_PX
    add edx, BOARD_Y
    add edx, edi

    mov r9d, eax
    add r9d, CELL_PX
    sub r9d, edi
    sub r9d, edi

    mov r8d, edx
    add r8d, CELL_PX
    sub r8d, edi
    sub r8d, edi

    mov rcx, r12
    mov [rsp + 32], r8d
    mov dword [rsp + 40], 9
    mov dword [rsp + 48], 9
    mov r8d, edx
    mov edx, eax
    call RoundRect

    dec esi
    jmp .snake_draw_loop

.draw_overlay:
    mov eax, [game_state]
    cmp eax, STATE_RUNNING
    je .draw_footer

    ; Overlay card
    mov rcx, r12
    mov rdx, [br_surface]
    call SelectObject
    mov rcx, r12
    mov rdx, [pen_border]
    call SelectObject
    mov rcx, r12
    mov edx, CARD_X1
    mov r8d, CARD_Y1
    mov r9d, CARD_X2
    mov dword [rsp + 32], CARD_Y2
    mov dword [rsp + 40], 16
    mov dword [rsp + 48], 16
    call RoundRect

    mov eax, [game_state]
    cmp eax, STATE_IDLE
    je .ov_idle
    cmp eax, STATE_PAUSED
    je .ov_paused
    cmp eax, STATE_WIN
    je .ov_win

    ; Game Over: format "Final score: X"
    lea rsi, [str_final_pfx]
    lea rdi, [txt_buf]
.cpy_pfx:
    mov al, [rsi]
    test al, al
    jz .fmt_sc
    mov [rdi], al
    inc rsi
    inc rdi
    jmp .cpy_pfx
.fmt_sc:
    mov eax, [score]
    call int_to_str
    lea rcx, [str_over_t]
    lea rsi, [txt_buf]
    lea rbp, [str_btn_again]
    jmp .ov_paint

.ov_idle:
    lea rcx, [str_idle_t]
    lea rsi, [str_idle_s]
    lea rbp, [str_btn_start]
    jmp .ov_paint
.ov_paused:
    lea rcx, [str_pause_t]
    lea rsi, [str_pause_s]
    lea rbp, [str_btn_resume]
    jmp .ov_paint
.ov_win:
    lea rcx, [str_win_t]
    lea rsi, [str_idle_s]
    lea rbp, [str_btn_again]

.ov_paint:
    mov edx, CARD_X1
    mov r8d, 240
    mov r9d, CARD_X2
    mov dword [rsp + 32], 276
    mov dword [rsp + 40], DT_CENTER | DT_VCENTER | DT_SINGLELINE
    mov dword [rsp + 48], COL_TEXT
    mov rax, [font_overlay]
    mov [rsp + 56], rax
    call draw_text

    mov rcx, rsi
    mov edx, CARD_X1
    mov r8d, 282
    mov r9d, CARD_X2
    mov dword [rsp + 32], 308
    mov dword [rsp + 40], DT_CENTER | DT_VCENTER | DT_SINGLELINE
    mov dword [rsp + 48], COL_MUTED
    mov rax, [font_body]
    mov [rsp + 56], rax
    call draw_text

    ; Speed selector row
    lea rcx, [str_speed_lbl]
    mov edx, 128
    mov r8d, SPD_Y1
    mov r9d, 176
    mov dword [rsp + 32], SPD_Y2
    mov dword [rsp + 40], DT_LEFT | DT_VCENTER | DT_SINGLELINE
    mov dword [rsp + 48], COL_MUTED
    mov rax, [font_label]
    mov [rsp + 56], rax
    call draw_text

    ; Chill pill
    mov rcx, r12
    mov rdx, [br_board]
    call SelectObject
    mov rcx, r12
    mov rdx, [pen_border]
    cmp dword [speed_idx], 0
    jne .chill_pen
    mov rdx, [pen_accent]
.chill_pen:
    call SelectObject
    mov rcx, r12
    mov edx, SPD_CHILL_X1
    mov r8d, SPD_Y1
    mov r9d, SPD_CHILL_X2
    mov dword [rsp + 32], SPD_Y2
    mov dword [rsp + 40], 8
    mov dword [rsp + 48], 8
    call RoundRect

    lea rcx, [str_chill]
    mov edx, SPD_CHILL_X1
    mov r8d, SPD_Y1
    mov r9d, SPD_CHILL_X2
    mov dword [rsp + 32], SPD_Y2
    mov dword [rsp + 40], DT_CENTER | DT_VCENTER | DT_SINGLELINE
    mov eax, COL_MUTED
    cmp dword [speed_idx], 0
    jne .chill_col
    mov eax, COL_HEAD
.chill_col:
    mov [rsp + 48], eax
    mov rax, [font_label]
    mov [rsp + 56], rax
    call draw_text

    ; Normal pill
    mov rcx, r12
    mov rdx, [pen_border]
    cmp dword [speed_idx], 1
    jne .norm_pen
    mov rdx, [pen_accent]
.norm_pen:
    call SelectObject
    mov rcx, r12
    mov edx, SPD_NORM_X1
    mov r8d, SPD_Y1
    mov r9d, SPD_NORM_X2
    mov dword [rsp + 32], SPD_Y2
    mov dword [rsp + 40], 8
    mov dword [rsp + 48], 8
    call RoundRect

    lea rcx, [str_normal]
    mov edx, SPD_NORM_X1
    mov r8d, SPD_Y1
    mov r9d, SPD_NORM_X2
    mov dword [rsp + 32], SPD_Y2
    mov dword [rsp + 40], DT_CENTER | DT_VCENTER | DT_SINGLELINE
    mov eax, COL_MUTED
    cmp dword [speed_idx], 1
    jne .norm_col
    mov eax, COL_HEAD
.norm_col:
    mov [rsp + 48], eax
    mov rax, [font_label]
    mov [rsp + 56], rax
    call draw_text

    ; Fast pill
    mov rcx, r12
    mov rdx, [pen_border]
    cmp dword [speed_idx], 2
    jne .fast_pen
    mov rdx, [pen_accent]
.fast_pen:
    call SelectObject
    mov rcx, r12
    mov edx, SPD_FAST_X1
    mov r8d, SPD_Y1
    mov r9d, SPD_FAST_X2
    mov dword [rsp + 32], SPD_Y2
    mov dword [rsp + 40], 8
    mov dword [rsp + 48], 8
    call RoundRect

    lea rcx, [str_fast]
    mov edx, SPD_FAST_X1
    mov r8d, SPD_Y1
    mov r9d, SPD_FAST_X2
    mov dword [rsp + 32], SPD_Y2
    mov dword [rsp + 40], DT_CENTER | DT_VCENTER | DT_SINGLELINE
    mov eax, COL_MUTED
    cmp dword [speed_idx], 2
    jne .fast_col
    mov eax, COL_HEAD
.fast_col:
    mov [rsp + 48], eax
    mov rax, [font_label]
    mov [rsp + 56], rax
    call draw_text

    ; Green primary button
    mov rcx, r12
    mov rdx, [br_body]
    call SelectObject
    mov rcx, r12
    mov rdx, [pen_null]
    call SelectObject
    mov rcx, r12
    mov edx, BTN_X1
    mov r8d, BTN_Y1
    mov r9d, BTN_X2
    mov dword [rsp + 32], BTN_Y2
    mov dword [rsp + 40], 10
    mov dword [rsp + 48], 10
    call RoundRect

    mov rcx, rbp
    mov edx, BTN_X1
    mov r8d, BTN_Y1
    mov r9d, BTN_X2
    mov dword [rsp + 32], BTN_Y2
    mov dword [rsp + 40], DT_CENTER | DT_VCENTER | DT_SINGLELINE
    mov dword [rsp + 48], COL_BTN_TEXT
    mov rax, [font_btn]
    mov [rsp + 56], rax
    call draw_text

.draw_footer:
    ; <kbd>Space</kbd> Pause   <kbd>R</kbd> Restart
    mov rcx, r12
    mov rdx, [br_surface]
    call SelectObject
    mov rcx, r12
    mov rdx, [pen_border]
    call SelectObject

    mov rcx, r12
    mov edx, 160
    mov r8d, 582
    mov r9d, 208
    mov dword [rsp + 32], 604
    mov dword [rsp + 40], 6
    mov dword [rsp + 48], 6
    call RoundRect

    lea rcx, [str_kbd_space]
    mov edx, 160
    mov r8d, 582
    mov r9d, 208
    mov dword [rsp + 32], 604
    mov dword [rsp + 40], DT_CENTER | DT_VCENTER | DT_SINGLELINE
    mov dword [rsp + 48], COL_TEXT
    mov rax, [font_label]
    mov [rsp + 56], rax
    call draw_text

    lea rcx, [str_pause_hint]
    mov edx, 214
    mov r8d, 582
    mov r9d, 265
    mov dword [rsp + 32], 604
    mov dword [rsp + 40], DT_LEFT | DT_VCENTER | DT_SINGLELINE
    mov dword [rsp + 48], COL_MUTED
    mov rax, [font_label]
    mov [rsp + 56], rax
    call draw_text

    mov rcx, r12
    mov rdx, [br_surface]
    call SelectObject
    mov rcx, r12
    mov rdx, [pen_border]
    call SelectObject
    mov rcx, r12
    mov edx, 276
    mov r8d, 582
    mov r9d, 298
    mov dword [rsp + 32], 604
    mov dword [rsp + 40], 6
    mov dword [rsp + 48], 6
    call RoundRect

    lea rcx, [str_kbd_r]
    mov edx, 276
    mov r8d, 582
    mov r9d, 298
    mov dword [rsp + 32], 604
    mov dword [rsp + 40], DT_CENTER | DT_VCENTER | DT_SINGLELINE
    mov dword [rsp + 48], COL_TEXT
    mov rax, [font_label]
    mov [rsp + 56], rax
    call draw_text

    lea rcx, [str_rst_hint]
    mov edx, 304
    mov r8d, 582
    mov r9d, 370
    mov dword [rsp + 32], 604
    mov dword [rsp + 40], DT_LEFT | DT_VCENTER | DT_SINGLELINE
    mov dword [rsp + 48], COL_MUTED
    mov rax, [font_label]
    mov [rsp + 56], rax
    call draw_text

    ; Blit memory DC to screen DC
    mov rcx, r13
    xor edx, edx
    xor r8d, r8d
    mov r9d, CLIENT_W
    mov dword [rsp + 32], CLIENT_H
    mov [rsp + 40], r12
    mov dword [rsp + 48], 0
    mov dword [rsp + 56], 0
    mov dword [rsp + 64], 0x00CC0020
    call BitBlt

    mov rcx, r12
    mov rdx, rbx
    call SelectObject
    mov rcx, r14
    call DeleteObject
    mov rcx, r12
    call DeleteDC

    add rsp, 80
    pop r14
    pop r13
    pop r12
    pop rsi
    pop rdi
    pop rbp
    pop rbx
    ret
