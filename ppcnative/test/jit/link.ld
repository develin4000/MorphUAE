SECTIONS {
	. = 0x2dd40000;
	.all : {
		*(.entry)
		*(.text*)
		*(.rodata*)
		*(.data*)
		*(.sdata*)
		*(.sbss*)
		*(.bss*)
		*(COMMON)
	}
	/DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
