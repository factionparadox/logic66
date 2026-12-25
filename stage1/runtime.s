# The LOGIC 66 runtime: the helpers every program carries with it.
#
# l66 holds a copy of this file and puts it after the assembly it writes. It
# talks to the Linux kernel directly and uses no C library.
#
# How values look:
#
#   truth, number   the 8 bytes themselves
#   text, bytes     address of:  length, then the bytes, then a 0
#   list            address of:  count, room, then 8 bytes for each item
#   record          address of:  8 bytes for each field
#   table           address of:  a list in which names and values take turns, with
#                   the names in order; so its count is twice what it holds
#   switch          the number of its position, from 0
#   a procedure     its address
#
# Text, lists and records are "held" values. Each sits just after a header:
#
#   -24  size       which size of block this is
#   -16  shape      0 text or bytes, 1 list of held values, 2 list of plain values,
#                   3 table of held values, 4 table of plain values,
#                   or the address of a record's shape (see rt_release)
#    -8  holders    how many places hold it; below zero means it is part of
#                   the program itself and is never handed back
#
# How the helpers are called:
#
#   - Values come in %rax, %rcx and %rdx, and the answer goes out in %rax.
#   - They never change %rbp. Any other register may be changed.
#   - Values handed in are only borrowed. A held value handed out belongs to
#     the caller, who must put it somewhere or release it.
#   - rt_where says which file and line is being run, for a refusal's report:
#     the file's number times 2^20, plus the line.

	.macro TEXT name, words
	.balign 8
	.quad 0, 0, -1
\name:	.quad 9f - 8f
8:	.ascii "\words"
9:	.byte 0
	.endm

	.section .rodata
	TEXT rt_empty, ""
	TEXT rt_true, "True"
	TEXT rt_false, "False"
	TEXT rt_overflow, "Number. Too large"
	TEXT rt_zero, "Division. By zero"
	TEXT rt_deep, "Calls. Too deep"
	TEXT rt_memory, "Memory. Exhausted"
	TEXT rt_output, "Output. Failed"
	TEXT rt_place, "List. No such place"
	TEXT rt_no_name, "Table. Has nothing called "
	TEXT rt_text_place, "Text. No such place"
	TEXT rt_cut, "Text. Cut inside a character"
	TEXT rt_letter, "Character. Not from 0 to 127"
	TEXT rt_zero_byte, "Text. Holds a zero byte"
	TEXT rt_no_command, "Command. Empty"
	TEXT rt_no_start, "Command. Did not start"
	TEXT rt_argument, "Argument. Not UTF-8"
	TEXT rt_byte_size, "Byte. Not from 0 to 255"
	TEXT rt_not_text, "Bytes. Not UTF-8"
	TEXT rt_a_file, "File"
	TEXT rt_e_exists, ". Already there"
	TEXT rt_e_unset, ". Not set"
	TEXT rt_e_missing, ". Not found"
	TEXT rt_e_denied, ". Not allowed"
	TEXT rt_e_folder, ". Is a folder"
	TEXT rt_e_utf8, ". Not UTF-8"
	TEXT rt_e_other, ". Failed"
	TEXT rt_restless, "Events. They never settle"
	TEXT rt_early, "Name. Used before it is made"
	TEXT rt_not_given, " has to be given"
	TEXT rt_given_twice, " is given differently in "
	TEXT rt_given_late, " can't change once it has been used, as it was in "
	TEXT rt_say_override, ". 'OVERRIDE' would settle it"
	TEXT rt_comma_line, ", line "
	TEXT rt_no_send, "Signal. Not allowed"
	TEXT rt_screen_ours, "\033[?1049h\033[?1000h\033[?1006h\033[?2004h"
	TEXT rt_screen_theirs, "\033[?2004l\033[?1006l\033[?1000l\033[0m\033[?25h\033[?1049l"
	TEXT rt_no_groups, "FOR_USER. Takes from 1 to 32 groups"
	TEXT rt_no_host, "Host name. Not allowed"
	TEXT rt_no_part, "Part of a file. Begins at 1, and is up to 1 GiB"
	TEXT rt_no_limit, "Limit. Not allowed"
	TEXT rt_no_power, "Power. Only the first program can change it"
	TEXT rt_no_keyboard, "Keyboard. Not there"
	TEXT rt_output_bytes, ". Printed something that is not UTF-8"
	TEXT rt_ended, ". Ended with "
	TEXT rt_contains_is, "contains\t"
	TEXT rt_file_is, "file\t"
	TEXT rt_service_is, "service\t"
	TEXT rt_while_is, "while\t"
	TEXT rt_how_is, "how\t"
	TEXT rt_package_is, "package\t"
	TEXT rt_c_nothing, ". Gave nothing"
	TEXT rt_c_text, ". Gave text that is not UTF-8"
	TEXT rt_c_refused, "C. Refused, without a proper reason"
	TEXT rt_when_is, "when\t"
	TEXT rt_worked_out, "\002"
	TEXT rt_fact_is, "fact\t"
	TEXT rt_rule_is, "rule\t"
	TEXT rt_space, " "
	TEXT rt_unit_mark, "\001unit "
	TEXT rt_unit_end, "\001"
	TEXT rt_no_hear, "Hardware. Can't be heard"
	TEXT rt_slash, "/"
	TEXT rt_safe_slash, "\\\\"
	TEXT rt_safe_tab, "\\t"
	TEXT rt_safe_line, "\\n"
	TEXT rt_tab, "\t"
	TEXT rt_newline, "\n"
	TEXT rt_head, "\n REFUSED\n -------             "
	TEXT rt_line_is, "\n\n    Line.      "
	TEXT rt_reason_is, "\n    Reason.    "
	TEXT rt_tail, "\n\n"
rt_signals:	.quad 0x10014A03	# SIGHUP, INT, USR1, USR2, TERM, CHLD and IO
rt_here_name:	.asciz "."
rt_root_name:	.asciz "/"
rt_loop_control: .asciz "/dev/loop-control"
rt_nothing:	.asciz "/dev/null"
rt_self:	.asciz "/proc/self/exe"
rt_path_name:	.ascii "PATH="
rt_home_name:	.ascii "HOME="
rt_usual_path:	.asciz "/usr/local/bin:/usr/bin:/bin"

	.data
	.balign 8
rt_print_to:	.quad 1		# where PRINT goes: a 'SYSTEM' sends it to 2,
				# because its description goes to 1
	.bss
	.balign 8
rt_guard:	.skip 8		# the innermost open 'ATTEMPT', or 0
rt_reason:	.skip 8		# why the last refusal happened
rt_where:	.skip 8		# the file and line being run
rt_floor:	.skip 8		# the stack may not go below this
rt_free:	.skip 8		# the next unused byte of memory
rt_limit:	.skip 8		# the end of that memory
rt_bins:	.skip 168	# blocks handed back, by size: 2^5 to 2^20 bytes
rt_stack:	.skip 8		# where the kernel put the arguments
rt_failed:	.skip 8		# why a command did not start
rt_pipe:	.skip 8		# the two ends of a pipe, for OUTPUT_OF; or 0
rt_printed:	.skip 8		# what came through it
rt_start_with:	.skip 8		# for START: the surroundings to give, or 0
rt_start_on:	.skip 8		# and the terminal, as text
rt_started:	.skip 8		# both again, for the command being started
rt_started_on:	.skip 8
rt_terminal:	.skip 64		# TAKE_TERMINAL: how the keyboard was
rt_terminal_taken: .skip 8
rt_user:	.skip 8		# FOR_USER: the groups, kept until the next one
rt_user_next:	.skip 8		# and whether it is for the next START
rt_user_number:	.skip 8
rt_started_for:	.skip 8		# the groups, for the command being started
rt_old_mask:	.skip 8		# the signals held back before NEXT_EVENT
rt_news:	.skip 16		# where news of hardware and the network comes
rt_news_text:	.skip 8192
rt_holding:	.skip 8		# whether it is holding any back now
rt_c_reason:	.skip 8		# why something refused while C was running, or 0
rt_c_where:	.skip 8		# and where that was
rt_whens:	.skip 8		# how many 'WHEN's have been told
rt_settling:	.skip 8		# how deep the stack was when facts began to settle,
				# or 0 if they aren't
rt_again:	.skip 8		# whether a fact has changed since
rt_begun:	.skip 8		# whether the events have looked once
rt_digits:	.skip 40	# room for one number, for the last report
	.text

# A program that uses C libraries is started by C, so that they can get ready
# first. It hands over the same words, one place further along.
	.ifdef RT_WITH_C
	.globl main
main:	leaq -8(%rsi), %rax
	movq %rax, rt_stack(%rip)
	.else
	.globl _start
_start:
	movq %rsp, rt_stack(%rip)
	.endif
	leaq -7340032(%rsp), %rax	# 7 MiB: inside Linux's usual 8 MiB stack
	movq %rax, rt_floor(%rip)
	xorl %ebp, %ebp
	call rt_main
	call rt_put_terminal_back
	movl $231, %eax			# exit_group(0)
	xorl %edi, %edi
	syscall

# ---------------------------------------------------------------------------
# Memory
# ---------------------------------------------------------------------------

# Find room for %rax bytes with the shape in %rcx. Gives the address, held
# once, and the block's whole size in %r9. Blocks come in powers of two up to
# a megabyte; anything larger is asked of the kernel by itself.
rt_alloc:
	addq $24, %rax
	cmpq $1048576, %rax
	ja 5f
	leaq -1(%rax), %rdx		# %rdx: the power of two, at least 5
	orq $16, %rdx
	bsrq %rdx, %rdx
	incq %rdx
	movq %rcx, %r10
	movl %edx, %ecx
	movl $1, %r9d
	shlq %cl, %r9			# %r9: the size itself
	movq %r10, %rcx
	leaq rt_bins(%rip), %r8		# a block handed back earlier?
	movq (%r8,%rdx,8), %rax
	testq %rax, %rax
	je 2f
	movq 8(%rax), %r10
	movq %r10, (%r8,%rdx,8)
1:	movq %rdx, (%rax)
	movq %rcx, 8(%rax)
	movq $1, 16(%rax)
	addq $24, %rax
	ret
2:	movq rt_free(%rip), %rax	# no: cut a new one
	movq rt_limit(%rip), %r10
	subq %rax, %r10
	cmpq %r9, %r10
	jb 3f
	leaq (%rax,%r9), %r10
	movq %r10, rt_free(%rip)
	jmp 1b
3:	pushq %rcx			# out of room: another 4 MiB
	pushq %rdx
	pushq %r9
	movl $4194304, %esi
	call rt_map
	movq %rax, rt_free(%rip)
	addq $4194304, %rax
	movq %rax, rt_limit(%rip)
	popq %r9
	popq %rdx
	popq %rcx
	jmp 2b
5:	pushq %rcx			# a large one: whole pages
	addq $4095, %rax
	andq $-4096, %rax
	movq %rax, %rsi
	pushq %rsi
	call rt_map
	popq %r9
	popq %rcx
	movq %r9, %rdx
	jmp 1b

# Ask the kernel for %rsi bytes, or refuse.
rt_map:
	xorl %edi, %edi
	movl $3, %edx			# read and write
	movl $0x22, %r10d		# private, not from a file
	movq $-1, %r8
	xorl %r9d, %r9d
	movl $9, %eax			# mmap
	syscall
	cmpq $-4096, %rax
	ja 1f
	ret
1:	leaq rt_memory(%rip), %rax
	jmp rt_refuse

# Hand back the block of the value in %rax, without looking inside it.
# Leaves %r8 alone.
rt_give_back:
	subq $24, %rax
	movq (%rax), %rcx
	cmpq $20, %rcx
	ja 1f
	leaq rt_bins(%rip), %rsi
	movq (%rsi,%rcx,8), %rdx
	movq %rdx, 8(%rax)
	movq %rax, (%rsi,%rcx,8)
	ret
1:	movq %rcx, %rsi
	movq %rax, %rdi
	movl $11, %eax			# munmap
	syscall
	ret

# One more place holds the value in %rax. Changes no registers.
rt_retain:
	cmpq $0, -8(%rax)
	jl 1f
	incq -8(%rax)
1:	ret

# One place fewer holds the value in %rax (which may be 0). When the last one
# lets go, the block is handed back and so is everything only it was holding.
#
# Values waiting to be handed back form a chain through their holder counts,
# starting at %r8. That way, no depth of nesting can run out of stack.
#
# A record's shape is: how many fields, which of them are held, then -1.
#
# A procedure as a value is normally the address of its code. In a program that
# has functions made on the spot, which remember what was around them, all are
# blocks like records instead: the address of the code, and then what it
# remembers. The code finds its block in %r10. RT_BLOCKS says so.
rt_release:
	testq %rax, %rax
	je 9f
	cmpq $0, -8(%rax)
	jl 9f
	decq -8(%rax)
	jne 9f
	movq %rax, %r8			# holders is now 0: the end of the chain
1:	movq %r8, %rax
	movq -8(%rax), %r8
	movq -16(%rax), %rcx
	testq %rcx, %rcx
	je 6f
	cmpq $2, %rcx
	je 6f
	cmpq $4, %rcx
	ja 4f
	movq (%rax), %rdx		# a list or table of held values
	jne 2f
3:	testq %rdx, %rdx		# a table where only the names are held
	je 6f
	movq (%rax,%rdx,8), %rsi	# (the name is one before the value)
	call 7f
	subq $2, %rdx
	jmp 3b
2:	testq %rdx, %rdx
	je 6f
	movq 8(%rax,%rdx,8), %rsi
	call 7f
	decq %rdx
	jmp 2b
4:	addq $8, %rcx			# a record
	movq (%rcx), %rdx
	testq %rdx, %rdx
	js 6f
	movq (%rax,%rdx,8), %rsi
	call 7f
	jmp 4b
6:	call rt_give_back
	testq %r8, %r8
	jne 1b
	ret
7:	testq %rsi, %rsi		# let go of the inner value in %rsi
	je 9f
	cmpq $0, -8(%rsi)
	jl 9f
	decq -8(%rsi)
	jne 9f
	movq %r8, -8(%rsi)
	movq %rsi, %r8
9:	ret

# Put the held value in %rax into the place at %rcx, releasing what was there.
rt_put:
	xchgq %rax, (%rcx)
	jmp rt_release

# Empty the place at %rcx. Leaves %rax alone.
rt_drop:
	pushq %rax
	xorl %eax, %eax
	xchgq %rax, (%rcx)
	call rt_release
	popq %rax
	ret

# Empty every held place in the current frame. Leaves %rax alone. The frame's
# list of places is at -8(%rbp): their offsets, then 0.
rt_leave:
	pushq %rax
	pushq %rbx
	movq -8(%rbp), %rbx
1:	movslq (%rbx), %rcx
	testq %rcx, %rcx
	je 2f
	addq $4, %rbx
	xorl %eax, %eax
	xchgq %rax, (%rbp,%rcx)
	call rt_release
	jmp 1b
2:	popq %rbx
	popq %rax
	ret

# ---------------------------------------------------------------------------
# Refusing
# ---------------------------------------------------------------------------

# Refuse, for the reason in %rax. Goes to the innermost 'ATTEMPT', emptying
# the frames in between, or ends the program with a report if there is none.
rt_refuse:
	movq rt_guard(%rip), %rcx
	testq %rcx, %rcx
	je 3f
	movq %rax, rt_reason(%rip)
	movq 8(%rcx), %rbx
1:	cmpq %rbx, %rbp
	je 2f
	call rt_leave
	movq (%rbp), %rbp
	jmp 1b
2:	cmpq rt_settling(%rip), %rbp	# if that stopped facts from settling, they
	jb 21f				# are no longer at it
	movq $0, rt_settling(%rip)
21:	movq rt_guard(%rip), %rcx
	movq (%rcx), %rdx
	movq %rdx, rt_guard(%rip)
	jmp *16(%rcx)
3:	movq %rax, %rbx
	call rt_put_terminal_back	# so that the report can be seen
	leaq rt_head(%rip), %rax
	call rt_complain
	movq rt_where(%rip), %rax
	shrq $20, %rax
	leaq rt_files(%rip), %rcx
	movq (%rcx,%rax,8), %rax
	call rt_complain
	leaq rt_line_is(%rip), %rax
	call rt_complain
	movq rt_where(%rip), %rax
	andl $1048575, %eax
	leaq rt_digits(%rip), %rdi
	call rt_format
	leaq rt_digits(%rip), %rax
	call rt_complain
	leaq rt_reason_is(%rip), %rax
	call rt_complain
	movq %rbx, %rax
	call rt_complain
	leaq rt_tail(%rip), %rax
	call rt_complain
	movl $231, %eax			# exit_group(1)
	movl $1, %edi
	syscall

rt_complain:
	movl $2, %edi

# Write the text in %rax to the open file in %edi. Gives 0 if it worked.
rt_write:
	movq (%rax), %rdx
	leaq 8(%rax), %rsi
rt_write_bytes:				# %rdx bytes from %rsi
1:	testq %rdx, %rdx
	je 3f
	movl $1, %eax
	syscall
	cmpq $-4, %rax			# interrupted: ask again
	je 1b
	testq %rax, %rax
	jle 4f
	addq %rax, %rsi			# the kernel may take only part of it
	subq %rax, %rdx
	jmp 1b
3:	xorl %eax, %eax
	ret
4:	movl $1, %eax
	ret

# SAY(text): like PRINT, but the line stays open.
rt_say:
	movl rt_print_to(%rip), %edi
	call rt_write
	testl %eax, %eax
	jne 1f
	ret
1:	leaq rt_output(%rip), %rax
	jmp rt_refuse

# STOP(number): end the program now, with this exit code.
rt_stop:
	pushq %rax
	call rt_put_terminal_back
	popq %rax
	movl %eax, %edi
	movl $231, %eax			# exit_group: every thread, if C began any
	syscall

# 'CONTAINS' text: add one line to the description a 'SYSTEM' gives:
# "contains", the file, the line and the name, with tabs between.
rt_contains:
	pushq %rbx
	movq %rax, %rbx
	leaq rt_contains_is(%rip), %rax
	call rt_tell_where
	movq %rbx, %rax
	call rt_tell_safely
	leaq rt_newline(%rip), %rax
	call rt_tell
	popq %rbx
	ret

# 'FILE': %rax holds the program's name, %rcx the file's, %rdx what is in it.
# The line is "file", the file and line it is from, "program/name", the text.
rt_file_given:
	pushq %rbx
	pushq %r12
	pushq %r13
	movq %rax, %rbx
	movq %rcx, %r12
	movq %rdx, %r13
	leaq rt_file_is(%rip), %rax
	call rt_tell_where
	movq %rbx, %rax
	call rt_tell_safely
	leaq rt_slash(%rip), %rax
	call rt_tell
	movq %r12, %rax
	call rt_tell_safely
	leaq rt_tab(%rip), %rax
	call rt_tell
	movq %r13, %rax
	call rt_tell_safely
	leaq rt_newline(%rip), %rax
	call rt_tell
	popq %r13
	popq %r12
	popq %rbx
	ret

# Tell the number, or the truth, in %rax.
rt_tell_number:
	leaq rt_digits(%rip), %rdi
	call rt_format
	leaq rt_digits(%rip), %rax
	jmp rt_tell
rt_tell_truth:
	testq %rax, %rax
	leaq rt_false(%rip), %rax
	leaq rt_true(%rip), %rcx
	cmovneq %rcx, %rax
	jmp rt_tell

# PLACE_OF(unit): where the unit will be. That isn't known here, so this gives
# a mark that cybrpk changes for the real name once it is settled.
rt_place_of:
	pushq %rbx
	movq %rax, %rcx
	leaq rt_unit_mark(%rip), %rax
	call rt_join
	movq %rax, %rbx
	leaq rt_unit_end(%rip), %rcx
	call rt_join
	xchgq %rax, %rbx
	call rt_release
	movq %rbx, %rax
	popq %rbx
	ret

# Tell the text in %rax as another part of the line, after a tab.
rt_tell_part:
	pushq %rax
	leaq rt_tab(%rip), %rax
	call rt_tell
	popq %rax
	jmp rt_tell_safely

# The same for every text in the list in %rax.
rt_tell_parts:
	pushq %rbx
	pushq %r12
	movq %rax, %rbx
	xorl %r12d, %r12d
1:	cmpq (%rbx), %r12
	jae 2f
	movq 16(%rbx,%r12,8), %rax
	call rt_tell_part
	incq %r12
	jmp 1b
2:	popq %r12
	popq %rbx
	ret

# Tell a list of text, %rax, with the word in %rcx between one and the next. If
# there are none, tell an empty one.
rt_tell_pairs:
	pushq %rbx
	pushq %r12
	pushq %r13
	movq %rax, %rbx
	movq %rcx, %r13
	xorl %r12d, %r12d
	cmpq $0, (%rbx)
	jne 1f
	leaq rt_empty(%rip), %rax
	call rt_tell_part
	jmp 2f
1:	movq 16(%rbx,%r12,8), %rax
	call rt_tell_part
	incq %r12
	cmpq (%rbx), %r12
	jae 2f
	movq %r13, %rax
	call rt_tell_part
	jmp 1b
2:	popq %r13
	popq %r12
	popq %rbx
	ret

# Begin a line of the description with the text in %rax and where we are.
rt_tell_where:
	call rt_tell
	movq rt_where(%rip), %rax
	shrq $20, %rax
	leaq rt_files(%rip), %rcx
	movq (%rcx,%rax,8), %rax
	call rt_tell
	leaq rt_tab(%rip), %rax
	call rt_tell
	movq rt_where(%rip), %rax
	andl $1048575, %eax
	leaq rt_digits(%rip), %rdi
	call rt_format
	leaq rt_digits(%rip), %rax
	call rt_tell
	leaq rt_tab(%rip), %rax
	jmp rt_tell

# Tell the text in %rax with every \, tab and new line in it written as \\, \t
# and \n, so that it can't be mistaken for another part of the description.
rt_tell_safely:
	pushq %rbx
	pushq %r12
	pushq %r13
	pushq %r14
	movq (%rax), %r12
	leaq 8(%rax), %rbx		# %rbx: the first byte not told yet
	addq %rbx, %r12			# %r12: the end
	movq %rbx, %r13			# %r13: the byte being looked at
1:	cmpq %r12, %r13
	jae 3f
	movzbl (%r13), %eax
	leaq rt_safe_slash(%rip), %r14
	cmpb $92, %al
	je 2f
	leaq rt_safe_tab(%rip), %r14
	cmpb $9, %al
	je 2f
	leaq rt_safe_line(%rip), %r14
	cmpb $10, %al
	je 2f
	incq %r13
	jmp 1b
2:	call 4f
	movq %r14, %rax
	call rt_tell
	incq %r13
	movq %r13, %rbx
	jmp 1b
3:	call 4f
	popq %r14
	popq %r13
	popq %r12
	popq %rbx
	ret
4:	movq %rbx, %rsi			# tell what lies between the two
	movq %r13, %rdx
	subq %rbx, %rdx
	movl $1, %edi
	call rt_write_bytes
	testl %eax, %eax
	jne 5f
	ret
5:	leaq rt_output(%rip), %rax
	jmp rt_refuse

# The same for every text in the list in %rax.
rt_contains_list:
	pushq %rbx
	pushq %r12
	movq %rax, %rbx
	xorl %r12d, %r12d
1:	cmpq (%rbx), %r12
	jae 2f
	movq 16(%rbx,%r12,8), %rax
	call rt_contains
	incq %r12
	jmp 1b
2:	popq %r12
	popq %rbx
	ret

rt_tell:
	movl $1, %edi
	call rt_write
	testl %eax, %eax
	jne 1f
	ret
1:	leaq rt_output(%rip), %rax
	jmp rt_refuse

# FORGET_KEYS(): throw away anything typed that nothing has read yet. If there
# is no keyboard, there is nothing to throw away.
rt_forget_keys:
	xorl %edi, %edi
	movl $0x540B, %esi		# TCFLSH
	xorl %edx, %edx			# what has come in
	movl $16, %eax			# ioctl
	syscall
	ret

# TAKE_TERMINAL(): have the whole terminal, as an editor does: every key as it
# is pressed, a screen of its own, and presses of the pointer. However the program
# ends, the terminal is put back as it was.
rt_take_terminal:
	cmpq $1, rt_print_to(%rip)
	jne 2f
	cmpq $0, rt_terminal_taken(%rip)
	jne 1f
	xorl %edi, %edi
	movl $0x5401, %esi		# TCGETS
	leaq rt_terminal(%rip), %rdx
	movl $16, %eax			# ioctl
	syscall
	testq %rax, %rax
	js 2f
	subq $72, %rsp
	leaq rt_terminal(%rip), %rsi
	movq %rsp, %rdi
	movl $8, %ecx
	rep movsq
	andl $~0x5EB, (%rsp)		# nothing done to what is typed
	andl $~0x804B, 12(%rsp)
	movb $0, 22(%rsp)
	movb $1, 23(%rsp)
	xorl %edi, %edi
	movl $0x5402, %esi		# TCSETS
	movq %rsp, %rdx
	movl $16, %eax
	syscall
	movq $1, rt_terminal_taken(%rip)
	leaq rt_resized(%rip), %rax	# hear when the size changes, so that KEYS
	movq %rax, (%rsp)		# comes back
	movq $0x04000000, 8(%rsp)	# SA_RESTORER
	leaq rt_resumed(%rip), %rax
	movq %rax, 16(%rsp)
	movq $0, 24(%rsp)
	movl $28, %edi			# SIGWINCH
	movq %rsp, %rsi
	xorl %edx, %edx
	movl $8, %r10d
	movl $13, %eax			# rt_sigaction
	syscall
	addq $72, %rsp
	leaq rt_screen_ours(%rip), %rax
	movl $1, %edi
	jmp rt_write
1:	ret
2:	leaq rt_no_keyboard(%rip), %rax
	jmp rt_refuse

rt_resized:
	ret
rt_resumed:
	movl $15, %eax			# rt_sigreturn
	syscall

# GIVE_TERMINAL_BACK(): the end of that. Does nothing if it wasn't taken.
rt_put_terminal_back:
	cmpq $0, rt_terminal_taken(%rip)
	je 1f
	movq $0, rt_terminal_taken(%rip)
	leaq rt_screen_theirs(%rip), %rax
	movl $1, %edi
	call rt_write
	xorl %edi, %edi
	movl $0x5402, %esi		# TCSETS
	leaq rt_terminal(%rip), %rdx
	movl $16, %eax
	syscall
1:	ret

# KEYS(milliseconds): what has been typed, as bytes, waiting that long for
# something; below 0 means for ever. Gives none if the time runs out or the size
# of the terminal changes.
rt_keys:
	subq $4104, %rsp
	movl $0, (%rsp)			# the keyboard, for something to read
	movl $1, 4(%rsp)
	movq %rax, %rdx
	movq %rsp, %rdi
	movl $1, %esi
	movl $7, %eax			# poll
	syscall
	xorl %edx, %edx
	testq %rax, %rax
	jle 1f
	xorl %edi, %edi
	movq %rsp, %rsi
	movl $4096, %edx
	xorl %eax, %eax			# read
	syscall
	movq %rax, %rdx
	cmpq $-4, %rax
	jne 2f
	xorl %edx, %edx
	jmp 1f
2:	testq %rax, %rax		# nothing more will ever come
	jle 3f
1:	movq %rdx, %rax
	pushq %rdx
	call rt_new_text
	popq %rcx
	movq %rsp, %rsi
	leaq 8(%rax), %rdi
	rep movsb
	addq $4104, %rsp
	ret
3:	addq $4104, %rsp
	leaq rt_no_keyboard(%rip), %rax
	jmp rt_refuse

# TERMINAL_SIZE(): how many lines it has, and how many characters in each. If
# that can't be known, the size they used to be.
rt_terminal_size:
	pushq %rbx
	subq $16, %rsp
	movl $0x00500018, (%rsp)	# 24 lines of 80
	movl $1, %edi
	movl $0x5413, %esi		# TIOCGWINSZ
	leaq 8(%rsp), %rdx
	movl $16, %eax			# ioctl
	syscall
	testq %rax, %rax
	js 1f
	cmpw $0, 8(%rsp)
	je 1f
	movl 8(%rsp), %eax
	movl %eax, (%rsp)
1:	movl $2, %eax
	xorl %ecx, %ecx
	call rt_new_list
	movq $2, (%rax)
	movzwl (%rsp), %ecx
	movq %rcx, 16(%rax)
	movzwl 2(%rsp), %ecx
	movq %rcx, 24(%rax)
	addq $16, %rsp
	popq %rbx
	ret

# ABOUT(name): five numbers about a file: its sort (1 a file, 2 a folder, 3 a
# link, 4 anything else), how many bytes are in it, when it last changed, in
# seconds since 1970, who may use it, as chmod counts, and 1 if it is a link. A
# link is described by what it leads to, unless that is nowhere.
rt_about:
	pushq %rax
	call rt_name
	popq %rax
	pushq $0			# is it a link?
	subq $152, %rsp
	pushq %rax
	leaq 8(%rax), %rdi
	leaq 8(%rsp), %rsi
	movl $6, %eax			# lstat
	syscall
	movq %rax, %rcx
	testq %rax, %rax
	js 3f
	movl 32(%rsp), %ecx
	andl $0170000, %ecx
	cmpl $0120000, %ecx
	jne 1f
	movq $1, 160(%rsp)
	movq (%rsp), %rdi
	addq $8, %rdi
	subq $152, %rsp			# where it leads, if that is anywhere
	movq %rsp, %rsi
	movl $4, %eax			# stat
	syscall
	testq %rax, %rax
	jne 4f
	movq %rsp, %rsi
	leaq 160(%rsp), %rdi
	movl $18, %ecx
	rep movsq
4:	addq $152, %rsp
	jmp 1f
3:	popq %rax
	addq $160, %rsp
	jmp rt_file_trouble
1:	popq %rax
	movl $5, %eax
	xorl %ecx, %ecx
	call rt_new_list
	movq $5, (%rax)
	movq 152(%rsp), %rcx
	movq %rcx, 48(%rax)
	movl 24(%rsp), %ecx		# st_mode
	movl %ecx, %edx
	andl $07777, %edx
	movq %rdx, 40(%rax)
	andl $0170000, %ecx
	movl $1, %edx
	cmpl $0100000, %ecx
	je 2f
	movl $2, %edx
	cmpl $0040000, %ecx
	je 2f
	movl $3, %edx
	cmpl $0120000, %ecx
	je 2f
	movl $4, %edx
2:	movq %rdx, 16(%rax)
	movq 48(%rsp), %rcx
	movq %rcx, 24(%rax)
	movq 88(%rsp), %rcx
	movq %rcx, 32(%rax)
	addq $160, %rsp
	ret

# KEY(): wait for one key and give its number, without Enter and without
# showing it. The keyboard is put back as it was, whatever the key.
rt_key:
	cmpq $1, rt_print_to(%rip)	# a 'SYSTEM' may not ask: it must always
	jne 9f				# say the same thing
	subq $136, %rsp			# two copies of its settings, and the key
	xorl %edi, %edi
	movl $0x5401, %esi		# TCGETS
	movq %rsp, %rdx
	movl $16, %eax			# ioctl
	syscall
	testq %rax, %rax
	js 8f
	movq %rsp, %rsi
	leaq 64(%rsp), %rdi
	movl $8, %ecx
	rep movsq
	andl $-12, 76(%rsp)		# not by the line, not shown, no signals
	movb $0, 86(%rsp)		# no time limit
	movb $1, 87(%rsp)		# one key is enough
	leaq 64(%rsp), %rdx
	call 7f
1:	xorl %edi, %edi
	leaq 128(%rsp), %rsi
	movl $1, %edx
	xorl %eax, %eax			# read
	syscall
	cmpq $-4, %rax			# interrupted: ask again
	je 1b
	pushq %rax
	leaq 8(%rsp), %rdx
	call 7f
	popq %rax
	cmpq $1, %rax
	jne 8f
	movzbl 128(%rsp), %eax
	addq $136, %rsp
	ret
7:	xorl %edi, %edi
	movl $0x5402, %esi		# TCSETS
	movl $16, %eax
	syscall
	ret
8:	addq $136, %rsp
9:	leaq rt_no_keyboard(%rip), %rax
	jmp rt_refuse

# PRINT(text)
rt_print:
	movl rt_print_to(%rip), %edi
	call rt_write
	testl %eax, %eax
	jne 1f
	leaq rt_newline(%rip), %rax
	call rt_write
	testl %eax, %eax
	jne 1f
	ret
1:	leaq rt_output(%rip), %rax
	jmp rt_refuse

# ---------------------------------------------------------------------------
# Text
# ---------------------------------------------------------------------------

# New text with room for %rax bytes. The bytes are the caller's to fill in.
rt_new_text:
	pushq %rax
	addq $9, %rax
	xorl %ecx, %ecx
	call rt_alloc
	popq %rcx
	movq %rcx, (%rax)
	movb $0, 8(%rax,%rcx)
	ret

# The texts in %rax and %rcx, one after the other, as new text.
rt_join:
	pushq %rax
	pushq %rcx
	movq (%rax), %rax
	addq (%rcx), %rax
	call rt_new_text
	popq %r9
	popq %r8
	leaq 8(%rax), %rdi
	movq (%r8), %rcx
	leaq 8(%r8), %rsi
	rep movsb
	movq (%r9), %rcx
	leaq 8(%r9), %rsi
	rep movsb
	ret

# Put the text in %rcx after the one in the place at %rax. If nothing else holds
# that one and its block has room, it stays where it is. Otherwise it moves to a
# new block, and a large one gets room to grow: so adding to it again and again
# doesn't copy it again and again.
rt_grow:
	pushq %rbx
	pushq %r12
	pushq %r13
	movq %rax, %rbx			# %rbx: the place
	movq %rcx, %r12			# %r12: what is added
	movq (%rbx), %r8
	movq (%r8), %r13
	addq (%r12), %r13		# %r13: how long it will be
	cmpq $1, -8(%r8)
	jne 2f
	movq -24(%r8), %rcx		# how large is the block?
	cmpq $20, %rcx
	ja 1f
	movl $1, %eax
	shlq %cl, %rax
	movq %rax, %rcx
1:	leaq 33(%r13), %rax
	cmpq %rcx, %rax
	ja 2f
	movq %r8, %rax
	jmp 4f
2:	leaq 9(%r13), %rax
	cmpq $524288, %rax		# up to here blocks double by themselves
	jb 3f
	addq %rax, %rax
3:	xorl %ecx, %ecx
	call rt_alloc
	movq (%rbx), %rsi
	movq (%rsi), %rcx
	movq %rcx, (%rax)
	addq $8, %rsi
	leaq 8(%rax), %rdi
	rep movsb
	xchgq %rax, (%rbx)
	call rt_release
	movq (%rbx), %rax
4:	leaq 8(%rax), %rdi
	addq (%rax), %rdi
	movq (%r12), %rcx
	leaq 8(%r12), %rsi
	rep movsb
	movb $0, (%rdi)
	movq %r13, (%rax)
	popq %r13
	popq %r12
	popq %rbx
	ret

# Are the texts in %rax and %rcx the same? Gives 1 or 0.
rt_same:
	leaq 8(%rax), %rsi
	leaq 8(%rcx), %rdi
	movq (%rax), %rdx
	xorl %eax, %eax
	cmpq (%rcx), %rdx
	jne 1f
	movq %rdx, %rcx
	cmpq %rax, %rax			# so that two empty texts are the same
	repe cmpsb
	sete %al
1:	ret

# SLICE(bytes, from, count)
rt_slice_bytes:
	xorl %r10d, %r10d
	jmp 1f

# SLICE(text, from, count)
rt_slice:
	movl $1, %r10d
1:	movq (%rax), %r8
	decq %rcx			# count places from 0 in here
	testq %rcx, %rcx
	js 8f
	testq %rdx, %rdx
	js 8f
	cmpq %r8, %rcx
	jg 8f
	subq %rcx, %r8
	cmpq %r8, %rdx
	jg 8f
	leaq 8(%rax,%rcx), %rsi
	testl %r10d, %r10d
	je 2f
					# neither end may be inside a character;
	movb (%rsi), %r9b		# the 0 after the text makes this safe
	andb $0xC0, %r9b
	cmpb $0x80, %r9b
	je 9f
	movb (%rsi,%rdx), %r9b
	andb $0xC0, %r9b
	cmpb $0x80, %r9b
	je 9f
2:	pushq %rsi
	movq %rdx, %rax
	call rt_new_text
	popq %rsi
	movq (%rax), %rcx
	leaq 8(%rax), %rdi
	rep movsb
	ret
8:	leaq rt_text_place(%rip), %rax
	jmp rt_refuse
9:	leaq rt_cut(%rip), %rax
	jmp rt_refuse

# BYTE_AT(text, place)
rt_byte_at:
	decq %rcx
	cmpq (%rax), %rcx
	jae 1f
	movzbl 8(%rax,%rcx), %eax
	ret
1:	leaq rt_text_place(%rip), %rax
	jmp rt_refuse

# CHARACTER(number)
rt_character:
	cmpq $127, %rax
	ja 1f
	pushq %rax
	movl $1, %eax
	call rt_new_text
	popq %rcx
	movb %cl, 8(%rax)
	ret
1:	leaq rt_letter(%rip), %rax
	jmp rt_refuse

# BYTE(number)
rt_byte:
	cmpq $255, %rax
	ja 1f
	pushq %rax
	movl $1, %eax
	call rt_new_text
	popq %rcx
	movb %cl, 8(%rax)
	ret
1:	leaq rt_byte_size(%rip), %rax
	jmp rt_refuse

# BYTES_OF(text): text is already bytes, so they share it.
rt_text_bytes:
	jmp rt_retain

# TEXT_OF(bytes): the same, once they are known to be UTF-8.
rt_bytes_text:
	pushq %rax
	leaq 8(%rax), %rsi
	movq (%rax), %rdx
	call rt_utf8
	testl %eax, %eax
	popq %rax
	jne rt_retain
	leaq rt_not_text(%rip), %rax
	jmp rt_refuse

# TEXT_OF(number)
rt_number_text:
	pushq %rax
	movl $31, %eax
	call rt_new_text
	movq %rax, %rdi
	popq %rax
	pushq %rdi
	call rt_format
	movb $0, (%rdi)
	popq %rax
	ret

# Write the number in %rax as text at %rdi, which has 32 bytes of room.
rt_format:
	movq %rax, %r8
	testq %rax, %rax
	jns 1f
	negq %rax			# unsigned from here, so the lowest is safe
1:	movl $10, %ecx
	leaq -24(%rsp), %rsi		# digits are made last first, below the stack
	movq %rsi, %r9
2:	xorl %edx, %edx
	divq %rcx
	addb $48, %dl
	decq %rsi
	movb %dl, (%rsi)
	testq %rax, %rax
	jne 2b
	testq %r8, %r8
	jns 3f
	decq %rsi
	movb $45, (%rsi)		# the minus sign
3:	movq %r9, %rcx
	subq %rsi, %rcx
	movq %rcx, (%rdi)
	addq $8, %rdi
	rep movsb
	ret

# Are the %rdx bytes at %rsi UTF-8? Gives 1 or 0.
rt_utf8:
	addq %rsi, %rdx			# %rdx: the end
1:	cmpq %rdx, %rsi
	jae 8f
	movzbl (%rsi), %eax
	incq %rsi
	testb $0x80, %al
	je 1b
	movl $0x80, %r8d		# the next byte must be from %r8 to %r9
	movl $0xBF, %r9d
	cmpb $0xC2, %al
	jb 9f
	movl $1, %ecx			# %ecx: how many bytes must follow
	cmpb $0xE0, %al
	jb 3f
	incl %ecx
	cmpb $0xF0, %al
	jae 2f
	cmpb $0xE0, %al
	jne 21f
	movl $0xA0, %r8d
21:	cmpb $0xED, %al
	jne 3f
	movl $0x9F, %r9d
	jmp 3f
2:	incl %ecx
	cmpb $0xF4, %al
	ja 9f
	jne 22f
	movl $0x8F, %r9d
22:	cmpb $0xF0, %al
	jne 3f
	movl $0x90, %r8d
3:	cmpq %rdx, %rsi
	jae 9f
	movzbl (%rsi), %eax
	cmpl %r8d, %eax
	jb 9f
	cmpl %r9d, %eax
	ja 9f
	movl $0x80, %r8d
	movl $0xBF, %r9d
	incq %rsi
	decl %ecx
	jne 3b
	jmp 1b
8:	movl $1, %eax
	ret
9:	xorl %eax, %eax
	ret

# ---------------------------------------------------------------------------
# Lists and records
# ---------------------------------------------------------------------------

# A new list with room for %rax items and the shape in %rcx. Its count is 0.
rt_new_list:
	leaq 16(,%rax,8), %rax
	call rt_alloc
	movq $0, (%rax)
	subq $40, %r9			# fill the block: header, count and room
	shrq $3, %r9
	movq %r9, 8(%rax)
	ret

# The address of place %rcx in the list in %rax.
rt_item:
	decq %rcx
	cmpq (%rax), %rcx
	jae 1f
	leaq 16(%rax,%rcx,8), %rax
	ret
1:	leaq rt_place(%rip), %rax
	jmp rt_refuse

# The list or record at the address in %rax is about to be changed. If any
# other place holds it too, put a copy here first. Gives the value.
rt_own:
	movq (%rax), %rcx
	cmpq $1, -8(%rcx)
	jne 1f
	movq %rcx, %rax
	ret
1:	pushq %rbx
	pushq %rax
	pushq %rcx
	movq -16(%rcx), %rax
	cmpq $4, %rax
	ja 5f
	movq (%rcx), %rax		# a list or table
	movq -16(%rcx), %rcx
	call rt_new_list
	popq %rcx
	movq (%rcx), %rdx
	movq %rdx, (%rax)
	testq $1, -16(%rcx)		# 1 and 3: everything in it is held
	jne 3f
	movq %rcx, %r8			# of plain values: only copy
	leaq 16(%r8), %rsi
	leaq 16(%rax), %rdi
	movq %rdx, %rcx
	rep movsq
	movq %r8, %rcx
	cmpq $4, -16(%rcx)
	jne 8f
2:	testq %rdx, %rdx		# but a table's names each gain a holder
	je 8f
	movq (%rcx,%rdx,8), %rsi
	subq $2, %rdx
	cmpq $0, -8(%rsi)
	jl 2b
	incq -8(%rsi)
	jmp 2b
3:	testq %rdx, %rdx		# of held values: each gains a holder
	je 8f
	movq 8(%rcx,%rdx,8), %rsi
	movq %rsi, 8(%rax,%rdx,8)
	cmpq $0, -8(%rsi)
	jl 4f
	incq -8(%rsi)
4:	decq %rdx
	jmp 3b
5:	movq %rax, %rcx			# a record
	movq (%rcx), %rax
	shlq $3, %rax
	pushq %rcx
	call rt_alloc
	popq %rbx
	popq %r8
	movq (%rbx), %rcx
	movq %r8, %rsi
	movq %rax, %rdi
	rep movsq
	movq %r8, %rcx
6:	addq $8, %rbx
	movq (%rbx), %rdx
	testq %rdx, %rdx
	js 8f
	movq (%rax,%rdx,8), %rsi
	cmpq $0, -8(%rsi)
	jl 6b
	incq -8(%rsi)
	jmp 6b
8:	decq -8(%rcx)			# this place lets go of the old one
	popq %rdx
	movq %rax, (%rdx)
	popq %rbx
	ret

# Add the item at the address in %rcx to the list at the address in %rax.
rt_add:
	pushq %rbx
	pushq %rcx
	pushq %rax
	call rt_own
	movq (%rax), %rdx
	cmpq 8(%rax), %rdx
	jb 1f
	movq %rax, %rbx			# full: move to one twice the size
	leaq 1(%rdx,%rdx), %rax
	movq -16(%rbx), %rcx
	call rt_new_list
	movq (%rbx), %rcx
	movq %rcx, (%rax)
	leaq 16(%rbx), %rsi
	leaq 16(%rax), %rdi
	rep movsq
	movq (%rsp), %rcx
	movq %rax, (%rcx)
	movq %rbx, %rcx
	movq %rax, %rbx
	movq %rcx, %rax
	call rt_give_back
	movq %rbx, %rax
1:	popq %rcx
	popq %rcx
	movq (%rcx), %rcx
	movq (%rax), %rdx
	movq %rcx, 16(%rax,%rdx,8)
	incq (%rax)
	popq %rbx
	ret

# Take place %rcx out of the list at the address in %rax. Those after it move up.
rt_take_item:
	pushq %rcx
	call rt_own
	popq %rcx
	decq %rcx
	cmpq (%rax), %rcx
	jae 1f
	movl $1, %edx
	jmp rt_close_up
1:	leaq rt_place(%rip), %rax
	jmp rt_refuse

# Take the %rdx words from place %rcx (from 0) out of the list or table in %rax,
# which is this caller's own, and release those that are held.
rt_close_up:
	pushq %rbx
	pushq %r12
	pushq %r13
	leaq 16(%rax,%rcx,8), %rdi
	leaq (%rdi,%rdx,8), %rsi
	movq (%rdi), %r12		# the first to go, and the last
	movq -8(%rsi), %r13
	movq -16(%rax), %rbx
	addq %rdx, %rcx
	subq %rdx, (%rax)
	negq %rcx
	addq (%rax), %rcx
	addq %rdx, %rcx
	cld
	rep movsq
	cmpq $2, %rbx			# a list of plain values: nothing to release
	je 3f
	movq %r12, %rax			# a list's item, or a table's name
	call rt_release
	cmpq $3, %rbx			# and a table's value, if it is held
	jne 3f
	movq %r13, %rax
	call rt_release
3:	popq %r13
	popq %r12
	popq %rbx
	ret

# SLICE(list, from, count)
rt_slice_list:
	movq (%rax), %r8
	decq %rcx
	testq %rcx, %rcx
	js 8f
	testq %rdx, %rdx
	js 8f
	cmpq %r8, %rcx
	jg 8f
	subq %rcx, %r8
	cmpq %r8, %rdx
	jg 8f
	leaq 16(%rax,%rcx,8), %rsi
	pushq %rsi
	pushq %rdx
	movq -16(%rax), %rcx
	movq %rdx, %rax
	call rt_new_list
	popq %rcx
	popq %rsi
	jmp rt_append
8:	leaq rt_place(%rip), %rax
	jmp rt_refuse

# The lists in %rax and %rcx, one after the other, as a new list.
rt_join_lists:
	pushq %rcx
	pushq %rax
	movq (%rcx), %rdx
	movq -16(%rax), %rcx
	movq (%rax), %rax
	addq %rdx, %rax
	call rt_new_list
	popq %rsi
	movq (%rsi), %rcx
	addq $16, %rsi
	call rt_append
	popq %rsi
	movq (%rsi), %rcx
	addq $16, %rsi

# Copy the %rcx items at %rsi to the end of the list in %rax, which has room.
rt_append:
	movq (%rax), %rdx
	leaq 16(%rax,%rdx,8), %rdi
	addq %rcx, (%rax)
	cmpq $1, -16(%rax)
	je 1f
	rep movsq
	ret
1:	testq %rcx, %rcx
	je 3f
	movq (%rsi), %rdx
	movq %rdx, (%rdi)
	cmpq $0, -8(%rdx)
	jl 2f
	incq -8(%rdx)
2:	addq $8, %rsi
	addq $8, %rdi
	decq %rcx
	jmp 1b
3:	ret

# ---------------------------------------------------------------------------
# Comparing
# ---------------------------------------------------------------------------

# Are the held values in %rax and %rcx, which are of one kind, the same all the
# way through? Gives 1 or 0.
rt_equal:
	cmpq %rax, %rcx
	jne 1f
	movl $1, %eax
	ret
1:	cmpq rt_floor(%rip), %rsp
	ja 2f
	leaq rt_deep(%rip), %rax
	jmp rt_refuse
2:	movq -16(%rax), %rdx
	testq %rdx, %rdx
	je rt_same
	pushq %rbx
	pushq %r12
	pushq %r13
	pushq %r14
	movq %rax, %rbx
	movq %rcx, %r12
	movq %rdx, %r13			# %r13: the shape
	cmpq $4, %rdx
	ja 5f
	movq (%rbx), %r14		# lists and tables: as many of each?
	cmpq (%r12), %r14
	jne 8f
3:	testq %r14, %r14
	je 7f
	movq 8(%rbx,%r14,8), %rax
	movq 8(%r12,%r14,8), %rcx
	decq %r14
	testq $1, %r13			# 1 and 3: everything in it is held
	jne 4f
	cmpq $4, %r13			# in a 4, the names are, at even places
	jne 31f
	testq $1, %r14
	je 4f
31:	cmpq %rax, %rcx
	jne 8f
	jmp 3b
4:	call rt_equal
	testl %eax, %eax
	je 8f
	jmp 3b
5:	cmpq -16(%r12), %r13		# only functions of one kind can differ in shape
	jne 8f
	xorl %r14d, %r14d		# a record: %r14 is the field
	addq $8, %r13			# %r13: which field is held next, or -1
51:	movq -16(%rbx), %rdx
	cmpq (%rdx), %r14
	jae 7f
	movq (%rbx,%r14,8), %rax
	movq (%r12,%r14,8), %rcx
	cmpq (%r13), %r14
	je 52f
	incq %r14
	cmpq %rax, %rcx
	jne 8f
	jmp 51b
52:	incq %r14
	addq $8, %r13
	call rt_equal
	testl %eax, %eax
	je 8f
	jmp 51b
7:	movl $1, %eax
	jmp 9f
8:	xorl %eax, %eax
9:	popq %r14
	popq %r13
	popq %r12
	popq %rbx
	ret

# Which of the texts in %rax and %rcx comes first, byte by byte? Sets the flags as
# if they were numbers being compared, for a signed jump.
rt_compare:
	leaq 8(%rax), %rsi
	leaq 8(%rcx), %rdi
	movq (%rax), %rdx
	movq (%rcx), %r8
	movq %rdx, %rcx
	cmpq %r8, %rcx
	cmovaq %r8, %rcx
	cmpq %rax, %rax			# in case there is nothing to compare
	repe cmpsb
	jne 1f
	cmpq %r8, %rdx			# one begins the other: the shorter is first
	ret
1:	movzbl -1(%rsi), %eax
	movzbl -1(%rdi), %ecx
	cmpl %ecx, %eax
	ret

# Is the value in %rcx in the list in %rax? %edx says how to compare: 0 as
# numbers, 1 as text, 2 all the way through. Gives 1 or 0.
rt_in_list:
	pushq %rbx
	pushq %r12
	pushq %r13
	pushq %r14
	movq %rax, %rbx
	movq %rcx, %r12
	movl %edx, %r13d
	xorl %r14d, %r14d
1:	cmpq (%rbx), %r14
	jae 4f
	movq 16(%rbx,%r14,8), %rax
	incq %r14
	movq %r12, %rcx
	testl %r13d, %r13d
	jne 2f
	cmpq %rax, %rcx
	jne 1b
	jmp 3f
2:	call rt_equal
	testl %eax, %eax
	je 1b
3:	movl $1, %eax
	jmp 5f
4:	xorl %eax, %eax
5:	popq %r14
	popq %r13
	popq %r12
	popq %rbx
	ret

# Put the list at the address in %rax in order. %rcx is the address of a list
# with room for twice as many plain values, to work in. %rdx says what comes
# first: 0 the lower number, 1 the earlier text, or the address of a function
# that is given two and says whether the first goes before the second. Two that
# are equal stay as they were.
#
# Everything is done in the work list. If the function refuses, the list itself
# has not been touched, and both still sit in places that will be emptied.
#
# That function may change any register but %rbp, so what matters is kept on the
# stack, at %rbx, which is saved around it.
rt_sort:
	pushq %rbx
	subq $80, %rsp
	movq %rsp, %rbx
	movq %rdx, 72(%rbx)		# 72: how
	movq (%rcx), %rcx
	movq %rcx, 64(%rbx)
	call rt_own
	movq %rax, 56(%rbx)		# 56: the list
	movq (%rax), %rcx
	movq %rcx, (%rbx)		#  0: how many
	leaq 16(%rax), %rsi
	movq 64(%rbx), %rdi
	addq $16, %rdi
	movq %rdi, 8(%rbx)		#  8: where they are now
	leaq (%rdi,%rcx,8), %rax
	movq %rax, 16(%rbx)		# 16: where they are going
	rep movsq
	movq $1, 24(%rbx)		# 24: the length of each run in order
1:	movq 24(%rbx), %rax		# each round merges runs, two by two
	cmpq (%rbx), %rax
	jae 8f
	movq $0, 32(%rbx)		# 32: the next to fill
2:	movq 32(%rbx), %rax
	cmpq (%rbx), %rax
	jae 7f
	movq %rax, 40(%rbx)		# 40: the next of the first run
	addq 24(%rbx), %rax
	cmpq (%rbx), %rax
	cmovaq (%rbx), %rax
	movq %rax, 48(%rbx)		# 48: the next of the second
	movq %rax, 64(%rbx)		# 64: the end of the first
3:	movq 40(%rbx), %rax		# is the first run used up?
	cmpq 64(%rbx), %rax
	jae 5f
	movq 48(%rbx), %rcx		# or the second?
	cmpq (%rbx), %rcx
	jae 4f
	movq 64(%rbx), %rdx
	addq 24(%rbx), %rdx
	cmpq %rdx, %rcx
	jae 4f
	movq 8(%rbx), %rdx		# neither: does the second's go first?
	movq (%rdx,%rax,8), %rsi
	movq (%rdx,%rcx,8), %rax
	movq %rsi, %rcx
	movq 72(%rbx), %rdx
	cmpq $1, %rdx
	ja 32f
	je 31f
	cmpq %rcx, %rax
	jl 6f
	jmp 4f
31:	call rt_compare
	jl 6f
	jmp 4f
32:	pushq %rbx
	movq 56(%rbx), %rsi
	cmpq $1, -16(%rsi)
	jne 33f				# the function owns what it is given, so if
	call rt_retain			# these are held, each gains a holder
	xchgq %rax, %rcx
	call rt_retain
	xchgq %rax, %rcx
33:	pushq %rax
	pushq %rcx
.ifdef RT_BLOCKS
	movq %rdx, %r10
	call *(%r10)
.else
	call *%rdx
.endif
	addq $16, %rsp
	popq %rbx
	testq %rax, %rax
	jne 6f
4:	movq 40(%rbx), %rax		# the first run's goes next
	incq 40(%rbx)
	jmp 61f
5:	movq 48(%rbx), %rcx		# only the second is left, if that
	cmpq (%rbx), %rcx
	jae 2b
	movq 64(%rbx), %rdx
	addq 24(%rbx), %rdx
	cmpq %rdx, %rcx
	jae 2b
6:	movq 48(%rbx), %rax		# the second run's goes next
	incq 48(%rbx)
61:	movq 8(%rbx), %rcx
	movq (%rcx,%rax,8), %rdx
	movq 32(%rbx), %rax
	movq 16(%rbx), %rcx
	movq %rdx, (%rcx,%rax,8)
	incq 32(%rbx)
	jmp 3b
7:	movq 8(%rbx), %rax		# a round is done: swap the two halves
	xchgq %rax, 16(%rbx)
	movq %rax, 8(%rbx)
	shlq $1, 24(%rbx)
	jmp 1b
8:	movq (%rbx), %rcx		# the same values, in a new order
	movq 8(%rbx), %rsi
	movq 56(%rbx), %rdi
	addq $16, %rdi
	rep movsq
	addq $80, %rsp
	popq %rbx
	ret

# ---------------------------------------------------------------------------
# Tables
# ---------------------------------------------------------------------------

# Where is the name in %rcx in the table in %rax? Gives its place, from 0, in
# %rax, with the flags saying "equal" if it is there. If not, that is where it
# would go.
rt_find_name:
	pushq %rbx
	pushq %r12
	pushq %r13
	pushq %r14
	movq %rax, %rbx
	movq %rcx, %r12
	xorl %r13d, %r13d		# it is at or after %r13, and before %r14
	movq (%rax), %r14
	shrq $1, %r14
1:	cmpq %r14, %r13
	jae 3f
	leaq (%r13,%r14), %rax
	shrq $1, %rax
	pushq %rax
	shlq $4, %rax
	movq 16(%rbx,%rax), %rcx
	movq %r12, %rax
	call rt_compare
	popq %rax
	je 4f
	jl 2f
	leaq 1(%rax), %r13
	jmp 1b
2:	movq %rax, %r14
	jmp 1b
3:	movq %r13, %rax
	testq %rsp, %rsp		# not equal
4:	leaq (%rax,%rax), %rax		# (leaves the flags alone)
	popq %r14
	popq %r13
	popq %r12
	popq %rbx
	ret

# The address of the value called %rcx in the table in %rax.
rt_lookup:
	pushq %rcx
	pushq %rax
	call rt_find_name
	popq %rdx
	popq %rcx
	jne 1f
	leaq 24(%rdx,%rax,8), %rax
	ret
1:	leaq rt_no_name(%rip), %rax
	call rt_join
	jmp rt_refuse

# The same for the table at the address in %rax, which is about to be changed. If
# the name isn't there it is added, with a value of 0 for the caller to replace.
rt_slot:
	pushq %rbx
	pushq %r12
	pushq %r13
	movq %rax, %rbx			# %rbx: the place; %r12: the name
	movq %rcx, %r12
	call rt_own
	movq %r12, %rcx
	call rt_find_name
	movq %rax, %r13			# %r13: where it is, or goes
	je 3f
	movq (%rbx), %rdx
	movq (%rdx), %rax
	addq $2, %rax
	cmpq 8(%rdx), %rax
	jbe 1f
	addq %rax, %rax			# full: move to one twice the size
	movq -16(%rdx), %rcx
	call rt_new_list
	movq (%rbx), %rdx
	movq (%rdx), %rcx
	movq %rcx, (%rax)
	leaq 16(%rdx), %rsi
	leaq 16(%rax), %rdi
	rep movsq
	movq %rax, (%rbx)
	movq %rdx, %rax
	call rt_give_back
1:	movq (%rbx), %rdx
	movq (%rdx), %rcx		# those after it move down, last first
	leaq 8(%rdx,%rcx,8), %rsi
	leaq 16(%rsi), %rdi
	subq %r13, %rcx
	std
	rep movsq
	cld
	addq $2, (%rdx)
	movq %r12, %rax
	call rt_retain
	movq %r12, 16(%rdx,%r13,8)
	movq $0, 24(%rdx,%r13,8)
3:	movq (%rbx), %rdx
	leaq 24(%rdx,%r13,8), %rax
	popq %r13
	popq %r12
	popq %rbx
	ret

# Take the name in %rcx, and its value, out of the table at the address in %rax.
rt_take_name:
	pushq %rcx
	call rt_own
	movq (%rsp), %rcx
	pushq %rax
	call rt_find_name
	popq %rdx
	popq %rcx
	jne 1f
	movq %rax, %rcx
	movq %rdx, %rax
	movl $2, %edx
	jmp rt_close_up
1:	leaq rt_no_name(%rip), %rax
	call rt_join
	jmp rt_refuse

# Is the name in %rcx in the table in %rax? Gives 1 or 0.
rt_in_table:
	call rt_find_name
	sete %al
	movzbl %al, %eax
	ret

# ---------------------------------------------------------------------------
# Options
# ---------------------------------------------------------------------------
#
# An option is seven numbers:
#
#    0	what it is now
#    8	how it came to be so: 0 its usual value, 1 set, 2 overridden, 3 added to
#   16	the file and line that did that, as in rt_where
#   24	the file and line that first used it, or 0
#   32	its name, as text
#   40	whether it is a held value
#   48	whether it has a value at all
#
# Two things keep a description honest. An option can't be set in two ways, and
# it can't change once it has been used: either way, what it means would depend
# on which came first.

# The address of the option in %rax, about to be used.
rt_option_read:
	cmpq $0, 48(%rax)
	je 2f
	cmpq $0, 24(%rax)
	jne 1f
	movq rt_where(%rip), %rcx
	movq %rcx, 24(%rax)
1:	ret
2:	movq 32(%rax), %rax
	leaq rt_not_given(%rip), %rcx
	call rt_join
	jmp rt_refuse

# Give the option at %rcx the value in %rax. %edx says how to compare values:
# 0 as numbers, and otherwise all the way through.
rt_option_set:
	movl $1, %esi
	jmp 1f
rt_option_override:
	movl $2, %esi
1:	pushq %rbx
	pushq %r12
	pushq %r13
	movq %rcx, %rbx			# %rbx: the option
	movq %rax, %r12			# %r12: the value
	movl %esi, %r13d		# %r13: 1 to set, 2 to override
	xorl %eax, %eax			# is it what the option holds already?
	cmpq $0, 48(%rbx)
	je 3f
	cmpl $1, %edx
	jae 2f
	cmpq (%rbx), %r12
	sete %al
	jmp 3f
2:	movq (%rbx), %rax
	movq %r12, %rcx
	call rt_equal
3:	movq 8(%rbx), %rcx
	cmpq %r13, %rcx			# overridden, and this doesn't override:
	jbe 4f				# then this counts for nothing
	cmpq $2, %rcx
	je 7f
4:	testq %rcx, %rcx		# still as usual, or overriding what isn't?
	je 5f
	cmpq $3, %rcx
	jne 40f
	cmpq $1, %r13
	je 9f
	jmp 5f
40:	cmpq %r13, %rcx
	jb 5f
	testl %eax, %eax		# set twice: the two must agree
	je 9f
	jmp 7f
5:	testl %eax, %eax
	jne 6f
	cmpq $0, 24(%rbx)
	jne 8f
6:	movq %r13, 8(%rbx)
	movq rt_where(%rip), %rcx
	movq %rcx, 16(%rbx)
	movq $1, 48(%rbx)
	xchgq %r12, (%rbx)		# leaves the old value to be released
7:	cmpq $0, 40(%rbx)
	je 71f
	movq %r12, %rax
	call rt_release
71:	popq %r13
	popq %r12
	popq %rbx
	ret
8:	leaq rt_given_late(%rip), %rcx
	movq 24(%rbx), %rdx
	leaq rt_empty(%rip), %rsi
	jmp rt_option_refuse
9:	leaq rt_given_twice(%rip), %rcx
	movq 16(%rbx), %rdx
	leaq rt_say_override(%rip), %rsi
	cmpq $2, %r13			# two overrides: no use suggesting that
	jne rt_option_refuse
	leaq rt_empty(%rip), %rsi
	jmp rt_option_refuse

# Add the value at the address in %rcx to the list that is the option at %rax.
# %edx says whether it is a held value.
rt_option_add:
	cmpq $2, 8(%rax)		# overridden: this counts for nothing
	je 3f
	pushq %rbx
	movq %rax, %rbx
	cmpq $0, 48(%rbx)
	je 4f
	cmpq $0, 24(%rbx)
	jne 5f
	cmpq $0, 8(%rbx)
	jne 2f
	movq $3, 8(%rbx)
	movq rt_where(%rip), %rdx
	movq %rdx, 16(%rbx)
2:	call rt_add
	popq %rbx
	ret
3:	testl %edx, %edx
	je 6f
	movq (%rcx), %rax
	jmp rt_release
4:	movq %rbx, %rax
	call rt_option_read		# refuses, since it has no value
5:	leaq rt_given_late(%rip), %rcx
	movq 24(%rbx), %rdx
	leaq rt_empty(%rip), %rsi
	jmp rt_option_refuse
6:	ret

# Refuse with: the name of the option at %rbx, the text in %rcx, the file and
# line in %rdx, and the text in %rsi.
rt_option_refuse:
	pushq %rsi
	pushq %rdx
	movq 32(%rbx), %rax
	call rt_join
	movq (%rsp), %rcx
	shrq $20, %rcx
	leaq rt_files(%rip), %rdx
	movq (%rdx,%rcx,8), %rcx
	call rt_join
	leaq rt_comma_line(%rip), %rcx
	call rt_join
	xchgq %rax, (%rsp)
	andl $1048575, %eax
	call rt_number_text
	movq %rax, %rcx
	popq %rax
	call rt_join
	popq %rcx
	call rt_join
	jmp rt_refuse

# ---------------------------------------------------------------------------
# Files
# ---------------------------------------------------------------------------

# The kernel ends names with a 0, so text used as one may not hold another.
# Refuses if the text in %rax does. Leaves %rax alone.
rt_name:
	leaq 8(%rax), %rdi
	movq (%rax), %rcx
	pushq %rax
	xorl %eax, %eax
	incq %rcx
	repne scasb
	popq %rax
	testq %rcx, %rcx
	jne 1f
	ret
1:	leaq rt_zero_byte(%rip), %rax
	jmp rt_refuse

# Refuse with the name in %rax, followed by what the kernel's error in %rcx
# means.
rt_file_trouble:
	leaq rt_e_missing(%rip), %rdx
	cmpq $-2, %rcx			# ENOENT
	je 1f
	leaq rt_e_denied(%rip), %rdx
	cmpq $-13, %rcx			# EACCES
	je 1f
	leaq rt_e_folder(%rip), %rdx
	cmpq $-21, %rcx			# EISDIR
	je 1f
	leaq rt_e_exists(%rip), %rdx
	cmpq $-17, %rcx			# EEXIST
	je 1f
	cmpq $-39, %rcx			# ENOTEMPTY
	je 1f
	leaq rt_e_other(%rip), %rdx
1:	pushq %rdx			# a reason is text, but a name may not be
	pushq %rax
	leaq 8(%rax), %rsi
	movq (%rax), %rdx
	call rt_utf8
	testl %eax, %eax
	popq %rax
	jne 2f
	leaq rt_a_file(%rip), %rax
2:	popq %rcx
	call rt_join
	jmp rt_refuse

# READ_FILE(name)
rt_read_file:
	pushq %rbx
	pushq %r12
	movq %rax, %rbx
	call rt_read_bytes
	movq %rax, %r12
	leaq 8(%rax), %rsi
	movq (%rax), %rdx
	call rt_utf8
	testl %eax, %eax
	je 1f
	movq %r12, %rax
	popq %r12
	popq %rbx
	ret
1:	movq %r12, %rax
	call rt_give_back
	movq %rbx, %rax
	leaq rt_e_utf8(%rip), %rcx
	call rt_join
	jmp rt_refuse

# READ_BYTES(name)
rt_read_bytes:
	pushq %rbx
	pushq %r12
	pushq %r13
	movq %rax, %rbx			# %rbx: the name
	call rt_name
	leaq 8(%rbx), %rdi
	movl $0x80000, %esi		# to read, and not for other programs
	xorl %edx, %edx
	movl $2, %eax			# open
	syscall
	testq %rax, %rax
	js 7f
	movl %eax, %edi
	call rt_read_all
	testq %rax, %rax
	js 7f
	popq %r13
	popq %r12
	popq %rbx
	ret
7:	movq %rax, %rcx
	movq %rbx, %rax
	jmp rt_file_trouble

# READ_PART(name, from, count): some of a file's bytes, the first being number 1. There
# are fewer if it ends before that. A disk is a file too, and can only be read so.
rt_read_part:
	pushq %rbx
	pushq %r12
	pushq %r13
	pushq %r14
	pushq %r15
	movq %rax, %rbx			# %rbx: the name
	leaq -1(%rcx), %r12		# %r12: how far in to begin
	movq %rdx, %r13			# %r13: how many are still to come
	testq %r12, %r12
	js 5f
	cmpq $0x40000000, %r13		# at most 1 GiB, and not below 0
	ja 5f
	call rt_name
	leaq 8(%rbx), %rdi
	movl $0x80000, %esi		# to read, and not for other programs
	xorl %edx, %edx
	movl $2, %eax			# open
	syscall
	testq %rax, %rax
	js 7f
	movq %rax, %r14			# %r14: the open file
	movq %r13, %rax
	call rt_new_text
	movq %rax, %r15			# %r15: what has been read
	movq $0, (%r15)
1:	testq %r13, %r13
	je 2f
	movq (%r15), %rax
	leaq 8(%r15,%rax), %rsi
	leaq (%r12,%rax), %r10
	movq %r13, %rdx
	movl %r14d, %edi
	movl $17, %eax			# pread64
	syscall
	cmpq $-4, %rax			# interrupted: ask again
	je 1b
	testq %rax, %rax
	js 6f
	je 2f
	addq %rax, (%r15)
	subq %rax, %r13
	jmp 1b
2:	movl %r14d, %edi
	movl $3, %eax			# close
	syscall
	movq (%r15), %rdx
	movb $0, 8(%r15,%rdx)
	movq %r15, %rax
	popq %r15
	popq %r14
	popq %r13
	popq %r12
	popq %rbx
	ret
5:	leaq rt_no_part(%rip), %rax
	jmp rt_refuse
6:	pushq %rax
	movl %r14d, %edi
	movl $3, %eax			# close
	syscall
	movq %r15, %rax
	call rt_give_back
	popq %rax
7:	movq %rax, %rcx
	movq %rbx, %rax
	jmp rt_file_trouble

# Everything that can be read from the open file in %edi, as bytes, closing it
# afterwards. Gives the kernel's error, which is below 0, if it can't be read.
rt_read_all:
	pushq %r12
	pushq %r13
	movl %edi, %r12d		# %r12: the open file
	movl $65000, %eax
	call rt_new_text
	movq %rax, %r13			# %r13: what has been read
	movq $0, (%r13)
1:	movq -24(%r13), %rcx		# how much more fits?
	cmpq $20, %rcx
	ja 2f
	movl $1, %edx
	shlq %cl, %rdx
	movq %rdx, %rcx
2:	subq $33, %rcx
	subq (%r13), %rcx
	jne 3f
	movq (%r13), %rax		# none: move to one twice the size
	addq %rax, %rax
	addq $64, %rax
	call rt_new_text
	movq (%r13), %rcx
	movq %rcx, (%rax)
	leaq 8(%r13), %rsi
	leaq 8(%rax), %rdi
	rep movsb
	xchgq %rax, %r13
	call rt_give_back
	jmp 1b
3:	movq %rcx, %rdx
	movq (%r13), %rsi
	leaq 8(%r13,%rsi), %rsi
	movl %r12d, %edi
	xorl %eax, %eax			# read
	syscall
	cmpq $-4, %rax			# interrupted: ask again
	je 1b
	testq %rax, %rax
	js 6f
	je 4f
	addq %rax, (%r13)
	jmp 1b
4:	movl %r12d, %edi
	movl $3, %eax			# close
	syscall
	movq (%r13), %rdx
	movb $0, 8(%r13,%rdx)
	movq %r13, %rax
	popq %r13
	popq %r12
	ret
6:	pushq %rax
	movl %r12d, %edi
	movl $3, %eax			# close
	syscall
	movq %r13, %rax
	call rt_give_back
	popq %rax
	popq %r13
	popq %r12
	ret

# NAMES_IN(folder): the name of everything in it, as bytes, in no order.
rt_names_in:
	pushq %rbx
	pushq %r12
	pushq %r13
	pushq %r14
	movq %rax, %rbx
	call rt_name
	leaq 8(%rbx), %rdi
	movl $0x90000, %esi		# to read, a folder, not for other programs
	xorl %edx, %edx
	movl $2, %eax			# open
	syscall
	testq %rax, %rax
	js 8f
	movq %rax, %r12			# %r12: the open folder
	xorl %eax, %eax
	movl $1, %ecx
	call rt_new_list
	pushq %rax			# (%rsp): the list, once the room is taken
	subq $8192, %rsp
1:	movl %r12d, %edi
	movq %rsp, %rsi
	movl $8192, %edx
	movl $217, %eax			# getdents64
	syscall
	testq %rax, %rax
	js 7f
	je 5f
	movq %rsp, %r13			# %r13: this entry; %r14: the end of them
	leaq (%rsp,%rax), %r14
2:	leaq 19(%r13), %rsi		# the name, after the entry's own numbers
	cmpb $'.', (%rsi)		# pass by . and ..
	jne 3f
	cmpb $0, 1(%rsi)
	je 4f
	cmpb $'.', 1(%rsi)
	jne 3f
	cmpb $0, 2(%rsi)
	je 4f
3:	movq %rsi, %rdi
	xorl %eax, %eax
	movq $-1, %rcx
	repne scasb
	notq %rcx
	leaq -1(%rcx), %rax
	call rt_new_text
	movq (%rax), %rcx
	leaq 19(%r13), %rsi
	leaq 8(%rax), %rdi
	rep movsb
	pushq %rax
	movq %rsp, %rcx
	leaq 8200(%rsp), %rax
	call rt_add
	popq %rax
4:	movzwl 16(%r13), %eax
	addq %rax, %r13
	cmpq %r14, %r13
	jb 2b
	jmp 1b
5:	addq $8192, %rsp
	movl %r12d, %edi
	movl $3, %eax			# close
	syscall
	popq %rax
	popq %r14
	popq %r13
	popq %r12
	popq %rbx
	ret
7:	movq %rax, %r13
	addq $8192, %rsp
	movl %r12d, %edi
	movl $3, %eax
	syscall
	popq %rax
	call rt_release
	movq %r13, %rax
8:	movq %rax, %rcx
	movq %rbx, %rax
	jmp rt_file_trouble

# PROGRAM_PLACE(): the full name of the file this program was started from.
rt_program_place:
	pushq %rbx
	subq $4096, %rsp
	leaq rt_self(%rip), %rdi
	movq %rsp, %rsi
	movl $4096, %edx
	movl $89, %eax			# readlink
	syscall
	testq %rax, %rax
	jle 1f
	movq %rax, %rbx
	movq %rsp, %rsi
	movq %rax, %rdx
	call rt_utf8
	testl %eax, %eax
	je 1f
	movq %rbx, %rax
	call rt_new_text
	movq %rsp, %rsi
	leaq 8(%rax), %rdi
	movq %rbx, %rcx
	rep movsb
	addq $4096, %rsp
	popq %rbx
	ret
1:	leaq rt_a_file(%rip), %rax
	leaq rt_e_other(%rip), %rcx
	call rt_join
	jmp rt_refuse

# WRITE_FILE(name, text)
rt_write_file:
	pushq %rbx
	pushq %r12
	movq %rax, %rbx
	movq %rcx, %r12
	call rt_name
	leaq 8(%rbx), %rdi
	movl $0x80241, %esi		# to write, made if missing, emptied first
	movl $0666, %edx
	movl $2, %eax			# open
	syscall
	testq %rax, %rax
	js 8f
	movl %eax, %edi
	movq %r12, %rax
	pushq %rdi
	call rt_write
	popq %rdi
	pushq %rax
	movl $3, %eax			# close
	syscall
	popq %rcx
	orq %rax, %rcx			# either may fail
	jne 9f
	popq %r12
	popq %rbx
	ret
8:	movq %rax, %rcx
	movq %rbx, %rax
	jmp rt_file_trouble
9:	movq %rbx, %rax
	xorl %ecx, %ecx
	jmp rt_file_trouble

# MAKE_FOLDER(name)
rt_make_folder:
	pushq %rax
	call rt_name
	popq %rax
	leaq 8(%rax), %rdi
	movl $0777, %esi		# less whatever the user's umask takes off
	movl $83, %edx			# mkdir
	jmp rt_on_file

# MAKE_RUNNABLE(name)
rt_make_runnable:
	pushq %rax
	call rt_name
	popq %rax
	leaq 8(%rax), %rdi
	movl $0755, %esi
	movl $90, %edx			# chmod
	jmp rt_on_file

# MAKE_LINK(name, target)
rt_make_link:
	pushq %rcx
	call rt_name
	xchgq %rax, (%rsp)
	call rt_name
	leaq 8(%rax), %rdi
	popq %rax
	leaq 8(%rax), %rsi
	movl $88, %edx			# symlink
	jmp rt_on_file

# REMOVE(name): remove a file, a link, or a folder with nothing in it.
rt_remove:
	call rt_name
	pushq %rax
	leaq 8(%rax), %rdi
	movl $87, %eax			# unlink
	syscall
	movq %rax, %rcx
	popq %rax
	movl $84, %edx			# rmdir
	cmpq $-21, %rcx			# EISDIR
	je rt_on_file
	testq %rcx, %rcx
	js rt_file_trouble
	ret

# MOVE(name, new name)
rt_move:
	pushq %rcx
	call rt_name
	xchgq %rax, (%rsp)
	call rt_name
	leaq 8(%rax), %rsi
	popq %rax
	leaq 8(%rax), %rdi
	movl $82, %edx			# rename

# Make the call numbered %edx, or refuse, naming the file in %rax.
rt_on_file:
	pushq %rax
	movl %edx, %eax
	syscall
	movq %rax, %rcx
	popq %rax
	testq %rcx, %rcx
	js rt_file_trouble
	ret

# EXISTS(name): is there anything there, even a link that leads nowhere?
rt_exists:
	pushq %rax
	call rt_name
	popq %rax
	pushq %rax
	leaq 8(%rax), %rdi
	subq $144, %rsp			# the kernel's answer, which isn't needed
	movq %rsp, %rsi
	movl $6, %eax			# lstat
	syscall
	addq $144, %rsp
	movq %rax, %rcx
	popq %rax
	testq %rcx, %rcx
	je 1f
	cmpq $-2, %rcx			# ENOENT
	je 2f
	cmpq $-20, %rcx			# ENOTDIR
	jne rt_file_trouble
2:	xorl %eax, %eax
	ret
1:	movl $1, %eax
	ret

# SETTING(name): something from the surroundings the program was started in,
# such as HOME.
rt_setting:
	pushq %rbx
	pushq %r12
	movq %rax, %rbx
	call rt_name
	movq rt_stack(%rip), %rdx
	movq (%rdx), %rcx
	leaq 16(%rdx,%rcx,8), %rdx
1:	movq (%rdx), %rdi
	addq $8, %rdx
	testq %rdi, %rdi
	je 8f
	leaq 8(%rbx), %rsi
	movq (%rbx), %rcx
	cmpq %rax, %rax
	repe cmpsb
	jne 1b
	cmpb $'=', (%rdi)
	jne 1b
	leaq 1(%rdi), %r12
	movq %r12, %rdi
	xorl %eax, %eax
	movq $-1, %rcx
	repne scasb
	notq %rcx
	decq %rcx
	pushq %rcx
	movq %r12, %rsi
	movq %rcx, %rdx
	call rt_utf8
	testl %eax, %eax
	je 9f
	popq %rax
	call rt_new_text
	movq (%rax), %rcx
	movq %r12, %rsi
	leaq 8(%rax), %rdi
	rep movsb
	popq %r12
	popq %rbx
	ret
8:	movq %rbx, %rax
	leaq rt_e_unset(%rip), %rcx
	call rt_join
	jmp rt_refuse
9:	movq %rbx, %rax
	leaq rt_e_utf8(%rip), %rcx
	call rt_join
	jmp rt_refuse

# ---------------------------------------------------------------------------
# Other programs
# ---------------------------------------------------------------------------

# ARGUMENTS()
rt_arguments:
	pushq %rbx
	pushq %r12
	pushq %r13
	movq rt_stack(%rip), %rbx	# the count, then the addresses
	movq (%rbx), %r12
	addq $16, %rbx			# the first is the program's own name
	xorl %eax, %eax
	movl $1, %ecx
	call rt_new_list
	pushq %rax
1:	decq %r12
	jle 3f
	movq (%rbx), %rdi
	addq $8, %rbx
	movq %rdi, %r13
	xorl %eax, %eax
	movq $-1, %rcx
	repne scasb
	notq %rcx
	decq %rcx
	pushq %rcx
	movq %rcx, %rdx
	movq %r13, %rsi
	call rt_utf8
	testl %eax, %eax
	je 4f
	movq (%rsp), %rax
	call rt_new_text
	popq %rcx
	movq %r13, %rsi
	leaq 8(%rax), %rdi
	rep movsb
	pushq %rax
	movq %rsp, %rcx			# the text's address, then the list's
	leaq 8(%rsp), %rax
	call rt_add
	popq %rax
	jmp 1b
3:	popq %rax
	popq %r13
	popq %r12
	popq %rbx
	ret
4:	popq %rcx
	popq %rax
	call rt_release
	leaq rt_argument(%rip), %rax
	jmp rt_refuse

# OUTPUT_OF(list of text): run another program and give what it prints. Refuses
# unless it ends with 0.
rt_output_of:
	pushq %rbx
	pushq %r12
	movq %rax, %rbx
	leaq rt_pipe(%rip), %rdi
	movl $0x80000, %esi		# closed by itself in new programs
	movl $293, %eax			# pipe2
	syscall
	testq %rax, %rax
	js 9f
	movq %rbx, %rax
	call rt_command			# this also reads: see there
	movq rt_printed(%rip), %r12
	movq $0, rt_printed(%rip)
	testq %rax, %rax
	jne 8f
	leaq 8(%r12), %rsi
	movq (%r12), %rdx
	call rt_utf8
	testl %eax, %eax
	je 7f
	movq %r12, %rax
	popq %r12
	popq %rbx
	ret
7:	movq %r12, %rax
	call rt_release
	movq 16(%rbx), %rax
	leaq rt_output_bytes(%rip), %rcx
	call rt_join
	jmp rt_refuse
8:	pushq %rax			# "NAME. Ended with 3"
	movq %r12, %rax
	call rt_release
	popq %rax
	call rt_number_text
	movq %rax, %r12
	leaq rt_ended(%rip), %rax
	movq %r12, %rcx
	call rt_join
	xchgq %rax, %r12
	call rt_release
	movq 16(%rbx), %rax
	movq %r12, %rcx
	call rt_join
	xchgq %rax, %r12
	call rt_release
	movq %r12, %rax
	jmp rt_refuse
9:	leaq rt_no_start(%rip), %rax
	jmp rt_refuse

# COMMAND(list of text): run another program and wait for it. Gives its exit
# code, or 128 and the signal's number if a signal ended it. Refuses if it
# could not be started. A name without a / is looked for along PATH.
#
# If rt_pipe is set, what the program prints goes into it, and is left in
# rt_printed.
#
# The new process borrows this one's memory until it has started, so it can
# say why it failed through rt_failed. It must never return from here.
rt_command:
	xorl %ecx, %ecx			# take START's wishes, so that they can't be
	xchgq %rcx, rt_start_with(%rip)	# left for the next command
	movq %rcx, rt_started(%rip)
	movq rt_start_on(%rip), %rcx
	movq %rcx, rt_started_on(%rip)
	xorl %ecx, %ecx
	xchgq %rcx, rt_user_next(%rip)
	testq %rcx, %rcx
	je 9f
	movq rt_user(%rip), %rcx
9:	movq %rcx, rt_started_for(%rip)
	pushq %rbx
	pushq %r12
	pushq %r13
	pushq %r14
	pushq %r15
	movq %rax, %rbx
	cmpq $0, (%rbx)
	je 8f
	movq (%rbx), %r12		# check every word before making anything
1:	movq 8(%rbx,%r12,8), %rax
	call rt_name
	decq %r12
	jne 1b
	movq 16(%rbx), %rax
	cmpq $0, (%rax)
	je 8f

	movq (%rbx), %rax		# the addresses the kernel wants, ending in 0
	leaq 8(,%rax,8), %rax
	xorl %ecx, %ecx
	call rt_alloc
	movq %rax, %r12			# %r12: the words
	movq (%rbx), %rcx
	movq $0, (%r12,%rcx,8)
2:	movq 8(%rbx,%rcx,8), %rdx
	addq $8, %rdx
	movq %rdx, -8(%r12,%rcx,8)
	decq %rcx
	jne 2b
	movq rt_stack(%rip), %rdx	# %r13: the surroundings, after the arguments
	movq (%rdx), %rcx
	leaq 16(%rdx,%rcx,8), %r13
	cmpq $0, rt_started(%rip)
	je 30f
	movq rt_started(%rip), %r13
30:
	movq $0, rt_failed(%rip)
	movl $58, %eax			# vfork
	syscall
	testq %rax, %rax
	js 7f
	jne 5f

	movq (%r12), %rdi		# --- the new process ---
	movq $-2, %r15			# %r15: the best reason so far
	cmpq $0, rt_pipe(%rip)
	je 20f
	pushq %rdi
	movl rt_pipe+4(%rip), %edi	# its output becomes the pipe
	movl $1, %esi
	movl $33, %eax			# dup2
	syscall
	popq %rdi
20:	cmpq $0, rt_holding(%rip)	# hold no signals back from it
	je 32f
	pushq %rdi
	movl $2, %edi			# SIG_SETMASK
	leaq rt_old_mask(%rip), %rsi
	xorl %edx, %edx
	movl $8, %r10d
	movl $14, %eax			# rt_sigprocmask
	syscall
	popq %rdi
32:	cmpq $0, rt_started(%rip)
	je 36f
	pushq %rdi			# START: in a session of its own
	movl $112, %eax			# setsid
	syscall
	movq rt_started_on(%rip), %rdi
	cmpq $0, (%rdi)
	je 35f
	addq $8, %rdi			# with this as its terminal
	movl $0x402, %esi		# to read and write, always at the end
	xorl %edx, %edx
	movl $2, %eax			# open
	syscall
	movq %rax, %r15
	testq %rax, %rax
	js 42f
	xorl %esi, %esi
33:	movl %r15d, %edi
	movl $33, %eax			# dup2, over 0, 1 and 2
	syscall
	incl %esi
	cmpl $3, %esi
	jb 33b
	cmpl $2, %r15d
	jbe 34f
	movl %r15d, %edi
	movl $3, %eax			# close
	syscall
34:	xorl %edi, %edi
	movl $0x540E, %esi		# TIOCSCTTY: Ctrl-C and the rest go to it
	xorl %edx, %edx
	movl $16, %eax			# ioctl
	syscall
	cmpq $-25, %rax			# ENOTTY: it is a file, for what it prints,
	jne 35f				# so give it nothing to read
	leaq rt_nothing(%rip), %rdi
	xorl %esi, %esi
	movl $2, %eax			# open
	syscall
	testq %rax, %rax
	jle 35f
	pushq %rax
	movl %eax, %edi
	xorl %esi, %esi
	movl $33, %eax			# dup2
	syscall
	popq %rdi
	movl $3, %eax			# close
	syscall
35:	movq $-2, %r15
	popq %rdi
36:	cmpq $0, rt_started_for(%rip)	# FOR_USER: become someone else
	je 39f
	pushq %rdi
	movq rt_started_for(%rip), %rbx
	movq (%rbx), %rcx
	subq $256, %rsp			# the kernel wants groups as 32 bits each
37:	movq 8(%rbx,%rcx,8), %rax
	movl %eax, -4(%rsp,%rcx,4)
	decq %rcx
	jne 37b
	movq %rsp, %rsi
	movq (%rbx), %rdi
	movl $116, %eax			# setgroups
	syscall
	testq %rax, %rax
	jne 38f
	movq 16(%rbx), %rdi		# the first group is the main one
	movl $106, %eax			# setgid
	syscall
	testq %rax, %rax
	jne 38f
	movq rt_user_number(%rip), %rdi
	movl $105, %eax			# setuid
	syscall
	testq %rax, %rax
	jne 38f
	movq %r13, %rdx			# and begin at home, if there is one
70:	movq (%rdx), %rsi
	addq $8, %rdx
	testq %rsi, %rsi
	je 71f
	leaq rt_home_name(%rip), %rdi
	movl $5, %ecx
	repe cmpsb
	jne 70b
	movq %rsi, %rdi
	movl $80, %eax			# chdir
	syscall
71:	addq $256, %rsp
	popq %rdi
	jmp 39f
38:	movq %rax, %r15			# couldn't, so don't run it at all
	jmp 42f
39:	movq %rdi, %rsi
21:	movb (%rsi), %al		# a / in the name: use it as it stands
	incq %rsi
	cmpb $'/', %al
	je 41f
	testb %al, %al
	jne 21b
	leaq rt_usual_path(%rip), %r14	# %r14: where in PATH
	movq %r13, %rdx
22:	movq (%rdx), %rsi
	addq $8, %rdx
	testq %rsi, %rsi
	je 23f
	leaq rt_path_name(%rip), %rdi
	movl $5, %ecx
	repe cmpsb
	jne 22b
	movq %rsi, %r14
23:	subq $4352, %rsp		# room to put folder, / and name together
24:	movq %rsp, %rdi
	leaq 4096(%rsp), %rdx
	movq %r14, %rsi
25:	movb (%rsi), %al
	testb %al, %al
	je 26f
	cmpb $':', %al
	je 26f
	cmpq %rdx, %rdi
	jae 31f
	movb %al, (%rdi)
	incq %rdi
	incq %rsi
	jmp 25b
26:	movq %rsi, %r14
	cmpq %rsp, %rdi			# an empty folder means this one
	jne 27f
	movb $'.', (%rdi)
	incq %rdi
27:	movb $'/', (%rdi)
	incq %rdi
	movq (%r12), %rsi
28:	cmpq %rdx, %rdi
	jae 29f
	movb (%rsi), %al
	movb %al, (%rdi)
	incq %rsi
	incq %rdi
	testb %al, %al
	jne 28b
	movq %rsp, %rdi
	movq %r12, %rsi
	movq %r13, %rdx
	movl $59, %eax			# execve: only returns if it failed
	syscall
	cmpq $-2, %rax			# not there: keep any better reason
	je 29f
	cmpq $-20, %rax
	je 29f
	movq %rax, %r15
29:	movb (%r14), %al		# on to the next folder
	testb %al, %al
	je 42f
	incq %r14
	jmp 24b
31:	incq %r14			# a folder's name too long to use: skip it
	movb (%r14), %al
	testb %al, %al
	je 42f
	cmpb $':', %al
	jne 31b
	jmp 29b
41:	movq %r12, %rsi
	movq %r13, %rdx
	movl $59, %eax			# execve
	syscall
	movq %rax, %r15
42:	movq %r15, rt_failed(%rip)
	movl $231, %eax			# exit_group(127)
	movl $127, %edi
	syscall

5:	movq %rax, %r14			# --- this process: it has started or failed ---
	cmpq $0, rt_pipe(%rip)
	je 60f
	movl rt_pipe+4(%rip), %edi	# keep only the end that is read
	movl $3, %eax			# close
	syscall
	movl rt_pipe(%rip), %edi
	movq $0, rt_pipe(%rip)
	call rt_read_all
	testq %rax, %rax
	jns 59f
	leaq rt_empty(%rip), %rax
59:	movq %rax, rt_printed(%rip)
60:	cmpq $0, rt_started(%rip)	# START doesn't wait, unless it failed
	je 63f
	cmpq $0, rt_failed(%rip)
	jne 63f
	movq %r12, %rax
	call rt_give_back
	movq %r14, %rax
	jmp 62f
63:	subq $16, %rsp
6:	movq %r14, %rdi
	movq %rsp, %rsi
	xorl %edx, %edx
	xorl %r10d, %r10d
	movl $61, %eax			# wait4
	syscall
	cmpq $-4, %rax			# interrupted: ask again
	je 6b
	movl (%rsp), %r15d
	addq $16, %rsp
	movq %r12, %rax
	call rt_give_back
	movl %r15d, %eax
	movl %r15d, %ecx
	andl $127, %ecx
	jne 61f
	shrl $8, %eax
	andl $255, %eax
	cmpl $127, %eax			# 127 may be the new process giving up
	jne 62f
	cmpq $0, rt_failed(%rip)
	jne 9f
	jmp 62f
61:	leal 128(%rcx), %eax
62:	popq %r15
	popq %r14
	popq %r13
	popq %r12
	popq %rbx
	ret
7:	movq %r12, %rax
	call rt_give_back
	call rt_close_pipe
	leaq rt_no_start(%rip), %rax
	jmp rt_refuse
8:	call rt_close_pipe
	leaq rt_no_command(%rip), %rax
	jmp rt_refuse
9:	xorl %eax, %eax
	xchgq %rax, rt_printed(%rip)
	call rt_release
	movq 16(%rbx), %rax
	movq rt_failed(%rip), %rcx
	jmp rt_file_trouble

# START(list of text, surroundings, terminal): start another program and carry
# on. Gives its number. The surroundings are texts like "HOME=/root", and it
# gets no others. If a terminal is named, the program has it to itself. A file
# may be named in its place, and what the program prints is added to that.
rt_start:
	pushq %rbx
	pushq %r12
	pushq %rax
	movq %rcx, %rbx
	movq %rdx, rt_start_on(%rip)
	movq %rdx, %rax
	call rt_name
	movq (%rbx), %rcx		# the addresses the kernel wants, ending in 0
	leaq 8(,%rcx,8), %rax
	xorl %ecx, %ecx
	call rt_alloc
	movq %rax, %r12
	movq (%rbx), %rcx
	movq $0, (%r12,%rcx,8)
1:	testq %rcx, %rcx
	je 2f
	movq 8(%rbx,%rcx,8), %rax
	pushq %rcx
	call rt_name
	popq %rcx
	addq $8, %rax
	movq %rax, -8(%r12,%rcx,8)
	decq %rcx
	jmp 1b
2:	movq %r12, rt_start_with(%rip)
	popq %rax
	call rt_command
	pushq %rax
	movq %r12, %rax
	call rt_give_back
	popq %rax
	popq %r12
	popq %rbx
	ret

# NEXT_EVENT(milliseconds): sleep until something happens to this program, or
# that long at most; below 0 means for ever. Gives a list of two numbers:
#
#   a program's number, and its exit code    a program it started has ended
#   0, and a signal's number                 it was sent SIGHUP, INT, USR1,
#                                            USR2 or TERM
#   0, and 29                                see HEAR_HARDWARE
#
# or an empty list if the time ran out.
#
# From the first call on, those signals are held back until this asks for
# them, so none can slip by between two calls.
rt_next_event:
	pushq %rbx
	pushq %r12
	subq $32, %rsp
	movq %rax, %rbx
	call rt_hold
1:	movq $-1, %rdi			# has any program ended?
	leaq 16(%rsp), %rsi
	movl $1, %edx			# WNOHANG
	xorl %r10d, %r10d
	movl $61, %eax			# wait4
	syscall
	testq %rax, %rax
	jg 4f
	leaq rt_signals(%rip), %rdi	# no: sleep until a signal comes
	xorl %esi, %esi
	xorl %edx, %edx
	testq %rbx, %rbx
	js 2f
	movq %rbx, %rax
	xorl %edx, %edx
	movl $1000, %ecx
	divq %rcx
	movq %rax, (%rsp)
	imulq $1000000, %rdx, %rdx
	movq %rdx, 8(%rsp)
	movq %rsp, %rdx
2:	movl $8, %r10d
	movl $128, %eax			# rt_sigtimedwait
	syscall
	cmpq $-11, %rax			# the time ran out
	je 6f
	testq %rax, %rax		# interrupted, or a program ended
	js 1b
	cmpq $17, %rax
	je 1b
	cmpq $29, %rax			# hardware: read all the news, so that the
	jne 3f				# next is announced too
	pushq %rax
	call rt_read_news
	popq %rax
3:	movq $0, (%rsp)
	movq %rax, 8(%rsp)
	jmp 5f
4:	movq %rax, (%rsp)
	movl 16(%rsp), %eax
	movl %eax, %ecx
	andl $127, %ecx
	leal 128(%rcx), %edx
	shrl $8, %eax
	andl $255, %eax
	testl %ecx, %ecx
	cmovne %edx, %eax
	movq %rax, 8(%rsp)
5:	movl $2, %eax
	xorl %ecx, %ecx
	call rt_new_list
	movq $2, (%rax)
	movq (%rsp), %rcx
	movq %rcx, 16(%rax)
	movq 8(%rsp), %rcx
	movq %rcx, 24(%rax)
	jmp 7f
6:	xorl %eax, %eax
	xorl %ecx, %ecx
	call rt_new_list
7:	addq $32, %rsp
	popq %r12
	popq %rbx
	ret

# Hold back the signals NEXT_EVENT gives, from the first time on.
rt_hold:
	cmpq $0, rt_holding(%rip)
	jne 1f
	movq $1, rt_holding(%rip)
	xorl %edi, %edi			# SIG_BLOCK
	leaq rt_signals(%rip), %rsi
	leaq rt_old_mask(%rip), %rdx
	movl $8, %r10d
	movl $14, %eax			# rt_sigprocmask
	syscall
1:	ret

# FOR_USER(number, groups): have the next START run as that user, in those groups,
# with the first as its main one. There can be up to 32 groups.
rt_for_user:
	movq (%rcx), %rdx
	decq %rdx
	cmpq $32, %rdx
	jae 1f
	movq %rax, rt_user_number(%rip)
	movq rt_user(%rip), %rax	# keep the list until then
	pushq %rcx
	testq %rax, %rax
	je 2f
	call rt_release
2:	popq %rcx
	cmpq $0, -8(%rcx)		# below 0: part of the program itself
	jl 3f
	incq -8(%rcx)
3:	movq %rcx, rt_user(%rip)
	movq $1, rt_user_next(%rip)
	ret
1:	leaq rt_no_groups(%rip), %rax
	jmp rt_refuse

# GIVE(name, user, group): make a file or folder theirs.
rt_give:
	pushq %rcx
	pushq %rdx
	pushq %rax
	call rt_name
	popq %rax
	leaq 8(%rax), %rdi
	popq %rcx
	popq %rsi
	pushq %rcx
	movl $94, %edx			# lchown, which takes its last in %rdx
	popq %rcx
	pushq %rax
	movl %edx, %eax
	movq %rcx, %rdx
	syscall
	movq %rax, %rcx
	popq %rax
	testq %rcx, %rcx
	js rt_file_trouble
	ret

# ALLOW(name, number): say who may use a file, as chmod does.
rt_allow:
	pushq %rcx
	pushq %rax
	call rt_name
	popq %rax
	popq %rsi
	leaq 8(%rax), %rdi
	movl $90, %edx			# chmod
	jmp rt_on_file

# HEAR_FOLDER(name): from now on, NEXT_EVENT also gives 0 and 29 when something is
# put in this folder.
rt_hear_folder:
	pushq %rax
	call rt_hold
	movq (%rsp), %rax
	call rt_name
	movq (%rsp), %rax
	leaq 8(%rax), %rdi
	movl $0x90000, %esi		# to read, as a folder, and not for others
	xorl %edx, %edx
	movl $2, %eax			# open
	syscall
	movq %rax, %rcx
	popq %rax
	testq %rcx, %rcx
	js rt_file_trouble
	movq %rcx, %rdi
	movl $1026, %esi		# F_NOTIFY
	movl $0x80000016, %edx		# written, made or renamed; again and again
	movl $72, %eax			# fcntl
	syscall
	testq %rax, %rax
	js 1f
	ret
1:	leaq rt_no_hear(%rip), %rax
	jmp rt_refuse

# HEAR_HARDWARE(): from now on, NEXT_EVENT also gives 0 and 29 when the kernel
# has news of any device, or of the network. It doesn't say what the news is:
# whoever asks can look at what they care about.
rt_hear_hardware:
	call rt_hold
	movl $15, %edx			# NETLINK_KOBJECT_UEVENT: devices
	movl $1, %ecx
	leaq rt_news(%rip), %rdi
	call 1f
	xorl %edx, %edx			# NETLINK_ROUTE: links, addresses, routes
	movl $0x51, %ecx
	leaq rt_news+8(%rip), %rdi
1:	cmpq $0, (%rdi)			# hearing it already
	jne 3f
	pushq %rbx
	pushq %r12
	movq %rdi, %r12
	subq $24, %rsp
	movq $16, (%rsp)		# the address: AF_NETLINK, and the groups
	movl %ecx, 8(%rsp)
	movl $16, %edi
	movl $0x80803, %esi		# SOCK_RAW, never waiting, not for others
	movl $41, %eax			# socket
	syscall
	testq %rax, %rax
	js 4f
	movq %rax, %rbx
	movq %rax, %rdi
	movq %rsp, %rsi
	movl $12, %edx
	movl $49, %eax			# bind
	syscall
	testq %rax, %rax
	js 4f
	movl $39, %eax			# getpid
	syscall
	movq %rbx, %rdi
	movl $8, %esi			# F_SETOWN: tell this program
	movq %rax, %rdx
	movl $72, %eax			# fcntl
	syscall
	movq %rbx, %rdi
	movl $4, %esi			# F_SETFL: with SIGIO, never waiting
	movl $0x2800, %edx
	movl $72, %eax
	syscall
	testq %rax, %rax
	js 4f
	movq %rbx, (%r12)
	addq $24, %rsp
	popq %r12
	popq %rbx
3:	ret
4:	leaq rt_no_hear(%rip), %rax
	jmp rt_refuse

# Read all that has come from either, and throw it away.
rt_read_news:
	pushq %rbx
	leaq rt_news(%rip), %rbx
	call 1f
	addq $8, %rbx
	call 1f
	popq %rbx
	ret
1:	movq (%rbx), %rdi
	testq %rdi, %rdi
	je 2f
	leaq rt_news_text(%rip), %rsi
	movl $8192, %edx
	xorl %eax, %eax			# read
	syscall
	testq %rax, %rax
	jg 1b
	cmpq $-105, %rax		# ENOBUFS: some was lost, but there is more
	je 1b
2:	ret

# SEND(program's number, signal's number). -1 means every program.
rt_send:
	movq %rax, %rdi
	movq %rcx, %rsi
	movl $62, %eax			# kill
	syscall
	testq %rax, %rax
	je 1f
	cmpq $-3, %rax			# it had already ended
	je 1f
	leaq rt_no_send(%rip), %rax
	jmp rt_refuse
1:	ret

# MOUNT(what, where, sort, options). Options are as the kernel takes them, and
# may begin with "ro" for something that can only be read. The sort "bind"
# makes a folder appear in a second place, and "change" gives one that is already
# there other options. What is brought in may also be a file with a disk in it, to
# be read and not written.
rt_mount:
	pushq %rbx
	pushq %r12
	pushq %r13
	pushq %r14
	movq %rax, %r12
	movq %rcx, %rbx
	movq %rdx, %r13
	movq %rsi, %r14
	call rt_name
	movq %rbx, %rax
	call rt_name
	movq %r13, %rax
	call rt_name
	movq %r14, %rax
	call rt_name
	leaq 8(%r12), %rdi
	leaq 8(%rbx), %rsi
	leaq 8(%r13), %rdx
	leaq 8(%r14), %r8
	xorl %r10d, %r10d
	cmpl $0x646E6962, (%rdx)	# "bind"
	jne 1f
	cmpb $0, 4(%rdx)
	jne 1f
	movl $0x1000, %r10d		# MS_BIND
1:	cmpl $0x6E616863, (%rdx)	# "chan", and then "ge"
	jne 11f
	cmpw $0x6567, 4(%rdx)
	jne 11f
	cmpb $0, 6(%rdx)
	jne 11f
	movl $32, %r10d			# MS_REMOUNT
11:	cmpw $0x6F72, (%r8)		# "ro", then the end or a comma
	jne 3f
	cmpb $0, 2(%r8)
	je 2f
	cmpb $',', 2(%r8)
	jne 3f
	incq %r8
2:	addq $2, %r8
	orl $1, %r10d			# MS_RDONLY
3:	movl $165, %eax			# mount
	syscall
	cmpl $0x1001, %r10d		# only being told a second time makes the second
	jne 4f				# place of a folder one that can't be written in
	testq %rax, %rax
	js 4f
	movl $0x1021, %r10d
	movl $165, %eax
	syscall
4:	cmpq $-15, %rax			# ENOTBLK: it is a file, and not a disk
	jne 5f
	call rt_mount_file
5:	movq %rax, %rcx
	movq %rbx, %rax
	popq %r14
	popq %r13
	popq %r12
	popq %rbx
	testq %rcx, %rcx
	js rt_file_trouble
	ret

# The same for a file with a disk in it, given as mount is: rdi, rsi, rdx, r10 and r8.
# The kernel stands one of its loop devices in for the file, and lets go of that by
# itself once nothing uses it. Gives what the kernel said, in rax.
rt_mount_file:
	pushq %rbx
	pushq %rbp
	pushq %r12
	pushq %r13
	pushq %r14
	subq $256, %rsp			# 232 bytes of settings, or the device's name
	movq %rsi, %r12			# where
	movq %rdx, %r13			# its sort
	movq %r10, %r14
	orq $1, %r14			# only to be read
	movl $0x80000, %esi		# to read, not for other programs
	xorl %edx, %edx
	movl $2, %eax			# open the file
	syscall
	movq %rax, %rbx
	testq %rax, %rax
	js 9f
	leaq rt_loop_control(%rip), %rdi
	movl $0x80002, %esi
	movl $2, %eax			# open
	syscall
	testq %rax, %rax
	js 8f
	movq %rax, %rbp
	movl %eax, %edi
	movl $0x4C82, %esi		# LOOP_CTL_GET_FREE: the number of one that is free
	movl $16, %eax			# ioctl
	syscall
	pushq %rax
	movl %ebp, %edi
	movl $3, %eax			# close
	syscall
	popq %rax
	testq %rax, %rax
	js 8f
	# Its name: /dev/loop and the number, written from the end.
	leaq 40(%rsp), %rdi
	movb $0, (%rdi)
	movl $10, %ecx
1:	xorl %edx, %edx
	divq %rcx
	addb $'0', %dl
	decq %rdi
	movb %dl, (%rdi)
	testq %rax, %rax
	jne 1b
	movabsq $0x6F6F6C2F7665642F, %rax	# "/dev/loo", and then "p"
	movb $'p', -1(%rdi)
	movq %rax, -9(%rdi)
	subq $9, %rdi
	movq %rdi, %rbp			# kept: the settings go elsewhere
	movl $0x80000, %esi
	xorl %edx, %edx
	movl $2, %eax			# open the device
	syscall
	testq %rax, %rax
	js 8f
	pushq %rax
	movl %eax, %edi
	movl $0x4C00, %esi		# LOOP_SET_FD: this file
	movq %rbx, %rdx
	movl $16, %eax			# ioctl
	syscall
	testq %rax, %rax
	js 7f
	# LOOP_SET_STATUS64. All of its settings are 0 but for 4, at 52: let go by itself.
	subq $232, %rsp
	movq %rsp, %rdi
	movl $29, %ecx
	xorl %eax, %eax
	rep stosq
	movl $4, 52(%rsp)
	movl 232(%rsp), %edi
	movl $0x4C04, %esi
	movq %rsp, %rdx
	movl $16, %eax			# ioctl
	syscall
	addq $232, %rsp
	movq %rbp, %rdi
	movq %r12, %rsi
	movq %r13, %rdx
	movq %r14, %r10			# r8 is as it was
	movl $165, %eax			# mount
	syscall
7:	popq %rdi			# the device
	pushq %rax
	movl $3, %eax			# close
	syscall
	popq %rax
8:	pushq %rax
	movl %ebx, %edi
	movl $3, %eax			# close the file
	syscall
	popq %rax
9:	addq $256, %rsp
	popq %r14
	popq %r13
	popq %r12
	popq %rbp
	popq %rbx
	ret

# MOVE_ROOT(folder): have what is mounted on that folder be the root of everything, for
# this program and all it starts. Its name is / from then on.
rt_move_root:
	pushq %rbx
	movq %rax, %rbx
	call rt_name
	leaq 8(%rbx), %rdi
	movl $80, %eax			# chdir
	syscall
	testq %rax, %rax
	js 1f
	leaq rt_here_name(%rip), %rdi
	leaq rt_root_name(%rip), %rsi
	xorl %edx, %edx
	movl $0x2000, %r10d		# MS_MOVE
	xorl %r8d, %r8d
	movl $165, %eax			# mount
	syscall
	testq %rax, %rax
	js 1f
	leaq rt_here_name(%rip), %rdi
	movl $161, %eax			# chroot
	syscall
	testq %rax, %rax
	js 1f
	leaq rt_root_name(%rip), %rdi
	movl $80, %eax			# chdir
	syscall
	testq %rax, %rax
	js 1f
	popq %rbx
	ret
1:	movq %rax, %rcx
	movq %rbx, %rax
	popq %rbx
	jmp rt_file_trouble

# LOAD_MODULE(file): give the kernel a part of itself that is kept in a file.
# If it has that part already, there is nothing to do.
rt_load_module:
	pushq %rbx
	pushq %r12
	movq %rax, %rbx
	call rt_name
	leaq 8(%rbx), %rdi
	movl $0x80000, %esi		# to read, not for other programs
	xorl %edx, %edx
	movl $2, %eax			# open
	syscall
	testq %rax, %rax
	js 2f
	movq %rax, %r12
	movl %eax, %edi
	leaq rt_empty+8(%rip), %rsi	# with no settings
	xorl %edx, %edx
	movl $313, %eax			# finit_module
	syscall
	pushq %rax
	movl %r12d, %edi
	movl $3, %eax			# close
	syscall
	popq %rax
	testq %rax, %rax
	je 1f
	cmpq $-17, %rax			# EEXIST
	jne 2f
1:	popq %r12
	popq %rbx
	ret
2:	movq %rax, %rcx
	movq %rbx, %rax
	popq %r12
	popq %rbx
	jmp rt_file_trouble

	.ifdef RT_WITH_C
# ---------------------------------------------------------------------------
# C
# ---------------------------------------------------------------------------
#
# C can't be stopped half-way: it has things of its own to put in order. So if a
# procedure that C has called refuses, the reason is kept, C is given 0, and the
# refusal goes on from where C was called, once C has come back.

# long l66_call(void *code, long count, const long *given): call a procedure or
# function of LOGIC 66 from C. Everything it is given, and its answer, must be a
# plain value.
	.globl l66_call
l66_call:
	xorl %eax, %eax
	cmpq $0, rt_c_reason(%rip)	# one has refused already: call no more
	jne 3f
	pushq %rbp
	movq %rsp, %rbp
	pushq %rbx
	pushq %r12
	pushq %r13
	pushq %r14
	pushq %r15
	pushq rt_where(%rip)		# at -48
	leaq 4f(%rip), %rax		# a record for rt_refuse, as 'ATTEMPT' makes
	pushq %rax
	pushq %rbp
	pushq rt_guard(%rip)		# at -72
	movq %rsp, rt_guard(%rip)
	cld
	xorl %ecx, %ecx
1:	cmpq %rsi, %rcx
	jae 2f
	pushq (%rdx,%rcx,8)
	incq %rcx
	jmp 1b
2:
.ifdef RT_BLOCKS
	movq %rdi, %r10
	call *(%r10)
.else
	call *%rdi
.endif
	movq -72(%rbp), %rcx
	movq %rcx, rt_guard(%rip)
5:	movq -48(%rbp), %rcx
	movq %rcx, rt_where(%rip)
	movq -8(%rbp), %rbx
	movq -16(%rbp), %r12
	movq -24(%rbp), %r13
	movq -32(%rbp), %r14
	movq -40(%rbp), %r15
	leave
3:	ret
4:	leaq -72(%rbp), %rsp		# it refused
	movq rt_reason(%rip), %rax
	movq %rax, rt_c_reason(%rip)
	movq rt_where(%rip), %rax
	movq %rax, rt_c_where(%rip)
	xorl %eax, %eax
	jmp 5b

# void l66_refuse(const char *why): for C to refuse, in the same way.
	.globl l66_refuse
l66_refuse:
	cmpq $0, rt_c_reason(%rip)
	jne 1f
	pushq %rbx
	pushq %r12
	pushq %r13
	pushq %r14
	pushq %r15
	pushq rt_where(%rip)
	popq rt_c_where(%rip)
	movq %rdi, %rax
	call rt_from_c
	testq %rax, %rax
	jne 2f
	leaq rt_c_refused(%rip), %rax
2:	movq %rax, rt_c_reason(%rip)
	popq %r15
	popq %r14
	popq %r13
	popq %r12
	popq %rbx
1:	ret

# The C text at %rax as our own. Gives 0 if it isn't UTF-8.
rt_from_c:
	pushq %rbx
	pushq %r12
	movq %rax, %rbx
	movq %rax, %rdi
	xorl %eax, %eax
	movq $-1, %rcx
	repne scasb
	notq %rcx
	leaq -1(%rcx), %r12
	movq %rbx, %rsi
	movq %r12, %rdx
	call rt_utf8
	testl %eax, %eax
	je 1f
	movq %r12, %rax
	call rt_new_text
	movq %rbx, %rsi
	leaq 8(%rax), %rdi
	movq %r12, %rcx
	rep movsb
1:	popq %r12
	popq %rbx
	ret

# C has just come back. If something refused meanwhile, go on refusing.
rt_after_c:
	cmpq $0, rt_c_reason(%rip)
	jne 1f
	cld
	ret
1:	xorl %eax, %eax
	xchgq %rax, rt_c_reason(%rip)
	movq rt_c_where(%rip), %rcx
	movq %rcx, rt_where(%rip)
	jmp rt_refuse

# %rax is what C gave, which must be something. %rcx is the name to blame.
rt_something:
	testq %rax, %rax
	je 1f
	ret
1:	movq %rcx, %rax
	leaq rt_c_nothing(%rip), %rcx
	call rt_join
	jmp rt_refuse

# %rax is where C has some bytes, and %rdx how many. They become our own. None at all
# may be anywhere, even nowhere.
rt_bytes_given:
	testq %rdx, %rdx
	js 2f
	je 1f
	testq %rax, %rax
	je 2f
1:	pushq %rbx
	pushq %r12
	movq %rax, %rbx
	movq %rdx, %r12
	movq %rdx, %rax
	call rt_new_text
	movq %rbx, %rsi
	leaq 8(%rax), %rdi
	movq %r12, %rcx
	rep movsb
	popq %r12
	popq %rbx
	ret
2:	xorl %eax, %eax
	jmp rt_something

# The same for text, which becomes our own.
rt_text_given:
	pushq %rcx
	call rt_something
	call rt_from_c
	popq %rcx
	testq %rax, %rax
	je 1f
	ret
1:	movq %rcx, %rax
	leaq rt_c_text(%rip), %rcx
	call rt_join
	jmp rt_refuse
	.endif

# HOST_NAME(text): what this computer is called.
rt_host_name:
	leaq 8(%rax), %rdi
	movq (%rax), %rsi
	movl $170, %eax			# sethostname
	syscall
	testq %rax, %rax
	je 1f
	leaq rt_no_host(%rip), %rax
	jmp rt_refuse
1:	ret

# SET_LIMIT(limit, amount): the most of something, by the kernel's number for it, that
# this program and those it starts may have.
rt_set_limit:
	cmpq $15, %rax			# there are 16 of them
	ja 1f
	testq %rcx, %rcx
	js 1f
	pushq %rcx			# what they have, and the most they may ask for
	pushq %rcx
	movl %eax, %esi
	xorl %edi, %edi			# this program
	movq %rsp, %rdx
	xorl %r10d, %r10d
	movl $302, %eax			# prlimit64
	syscall
	addq $16, %rsp
	testq %rax, %rax
	je 2f
1:	leaq rt_no_limit(%rip), %rax
	jmp rt_refuse
2:	ret

# TAKE_RESTART_KEYS(): have Ctrl-Alt-Delete send SIGINT to the first program,
# in place of restarting the computer at once.
rt_take_keys:
	xorl %edx, %edx
	jmp 1f
# POWER_OFF() and RESTART(): put everything on its disk, then do it.
rt_power_off:
	movl $0x4321FEDC, %edx
	jmp 1f
rt_restart:
	movl $0x01234567, %edx
1:	pushq %rdx
	movl $162, %eax			# sync
	syscall
	popq %rdx
	movl $0xFEE1DEAD, %edi
	movl $0x28121969, %esi
	xorl %r10d, %r10d
	movl $169, %eax			# reboot
	syscall
	testq %rax, %rax
	je 2f
	leaq rt_no_power(%rip), %rax
	jmp rt_refuse
2:	ret

# Close both ends of the pipe, if one was made for a command that never ran.
rt_close_pipe:
	cmpq $0, rt_pipe(%rip)
	je 1f
	movl rt_pipe(%rip), %edi
	movl $3, %eax
	syscall
	movl rt_pipe+4(%rip), %edi
	movl $3, %eax
	syscall
	movq $0, rt_pipe(%rip)
1:	ret
	.section .note.GNU-stack,"",@progbits
