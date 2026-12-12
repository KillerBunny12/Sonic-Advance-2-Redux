    .section .rdata,"dr"
#define R(name, file) .balign 16; .globl res_##name; res_##name: .incbin file; .globl res_##name##_end; res_##name##_end: .byte 0
R(font_reg, "res/ChakraPetch-Regular.ttf")
R(font_semi, "res/ChakraPetch-SemiBold.ttf")
R(font_bold, "res/ChakraPetch-Bold.ttf")
R(font_boldit, "res/ChakraPetch-BoldItalic.ttf")
R(font_saira, "res/SairaCondensed-ExtraBold.ttf")
R(logo, "res/logo.png")
R(shadow, "res/shadow.png")
R(intro, "res/intro.ogg")
R(loop, "res/loop.ogg")
R(video, "res/background.mp4")
