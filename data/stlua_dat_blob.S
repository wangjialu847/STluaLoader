.section .data
.align 4
.globl sl_dat_blob
.type sl_dat_blob, @object
sl_dat_blob:
.incbin "out/stlua.dat", 0, 8359064
.globl sl_dat_blob_len
.type sl_dat_blob_len, @object
sl_dat_blob_len:
.quad 8359064
.globl sl_probe_rva
.type sl_probe_rva, @object
sl_probe_rva:
.quad 30444392
.globl sl_probe_min
.type sl_probe_min, @object
sl_probe_min:
.quad 1
