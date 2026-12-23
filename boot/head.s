# The head of boot/start.efi: what the computer's firmware reads to know that this
# is a program, and where its parts go. It is in Microsoft's form, PE32+, which is
# the one firmware takes. The addresses in memory are the same as those in the
# file, and nothing in the program depends on where it is loaded.

	.section .head, "a"
start_of_it:
	.ascii "MZ"
	.fill 58, 1, 0
	.long 64			# where the next part is
	.ascii "PE\0\0"
	.word 0x8664			# for x86-64
	.word 3				# sections
	.long 0, 0, 0
	.word first_section - optional	# size of the part called optional, which isn't
	.word 0x0206			# it runs, and has no list of lines or names

optional:
	.word 0x20B			# PE32+
	.byte 1, 0
	.long text_size, data_size, 0
	.long entry - start_of_it
	.long 0x1000
	.quad 0				# it would like to be nowhere in particular
	.long 4096, 4096		# in memory and in the file, by whole pages
	.word 0, 0, 0, 0, 2, 0
	.long 0
	.long whole_size, 4096, 0
	.word 10			# a program for firmware
	.word 0x100			# what isn't code need not be runnable
	.quad 0, 0, 0, 0
	.long 0, 6
	.quad 0, 0, 0, 0, 0		# five kinds of list that it doesn't have
	.long moves - start_of_it, 12	# and the places to change if it is moved: none

first_section:
	.ascii ".text\0\0\0"
	.long text_size, 0x1000, text_size, 0x1000, 0, 0, 0
	.long 0x60000020		# code: may be read and run
	.ascii ".data\0\0\0"
	.long data_size, data_start, data_size, data_start, 0, 0, 0
	.long 0xC0000040		# may be read and changed
	.ascii ".reloc\0\0"
	.long 4096, moves_start, 4096, moves_start, 0, 0, 0
	.long 0x42000040

	.section .moves, "a"
moves:	.long 0, 12			# a page with two places in it that mean nothing
	.word 0, 0

	.section .text.entry, "ax"
	.globl entry
entry:					# what it is given stays where it is
	subq $40, %rsp
	call start_mondas
	addq $40, %rsp
	ret

	.section .note.GNU-stack, "", @progbits
