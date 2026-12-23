/* Embeds the trained champion brain. Assemble from the repo root (.incbin path). */
    .section .rodata
    .balign 4
    .global g_neat_blob_start
    .global g_neat_blob_end
g_neat_blob_start:
    .incbin "assets/champion.neat"
g_neat_blob_end:
    .balign 4
