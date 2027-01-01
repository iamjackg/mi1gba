	.section .rodata
	.balign 4
	.global sweep_data, sweep_end
sweep_data:
	.incbin "sweep.bin"
sweep_end:
	.space 1024
