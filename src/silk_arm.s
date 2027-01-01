@ The inner loops of silk.cpp, which has the same ones in C++ for the PC. They have to give exactly the same results.
@
@ A multiplication takes less time if its second factor is small, so that's always the filter's.
@
@ SPDX-License-Identifier: GPL-3.0-or-later
	.section .iwram, "ax", %progbits
	.arm
	.align 2

@ void silkMouth(s32 *at, const s32 *filter, int groups)
@
@ Makes four samples at a time. Each of the 16 samples before them is loaded once and added to all four, with a different part of
@ the filter for each. The five registers k0 to k4 always have the parts of the filter that the next two samples need. Loading
@ registers in pairs is faster, but the lowest one always gets the first value, which is why their order looks random.
at	.req r0
filter	.req r1
groups	.req r2
n0	.req r3
n1	.req r4
n2	.req r5
n3	.req r6
k0	.req r7
k1	.req r8
k2	.req r9
k3	.req r10
k4	.req r11
x0	.req r12
x1	.req lr

@ Loads f0 and f1, which are the next parts of the filter. f2 to f4 are the ones before them, the last one first.
.macro	pair first, second, f1, f0, f2, f3, f4
	ldmia	filter!, {\first, \second}
	ldmia	at!, {x0, x1}
	mla	n0, x0, \f0, n0
	mla	n1, x0, \f2, n1
	mla	n2, x0, \f3, n2
	mla	n3, x0, \f4, n3
	mla	n0, x1, \f1, n0
	mla	n1, x1, \f0, n1
	mla	n2, x1, \f2, n2
	mla	n3, x1, \f3, n3
.endm

	.global silkMouth
	.type silkMouth, %function
silkMouth:
	stmfd	sp!, {r4-r11, lr}
1:	ldmia	at, {n0-n3}
	sub	at, at, #64
	mov	n0, n0, lsl #12
	mov	n1, n1, lsl #12
	mov	n2, n2, lsl #12
	mov	n3, n3, lsl #12

	ldmia	filter!, {k0, k1}
	ldmia	at!, {x0, x1}
	mla	n0, x0, k0, n0
	mla	n0, x1, k1, n0
	mla	n1, x1, k0, n1
	ldmia	filter!, {k2, k3}
	ldmia	at!, {x0, x1}
	mla	n0, x0, k2, n0
	mla	n1, x0, k1, n1
	mla	n2, x0, k0, n2
	mla	n0, x1, k3, n0
	mla	n1, x1, k2, n1
	mla	n2, x1, k1, n2
	mla	n3, x1, k0, n3
	pair	k0, k4,  k4, k0, k3, k2, k1
	pair	k1, k2,  k2, k1, k4, k0, k3
	pair	k0, k3,  k3, k0, k2, k1, k4
	pair	k1, k4,  k4, k1, k3, k0, k2
	pair	k0, k2,  k2, k0, k4, k1, k3
	pair	k1, k3,  k3, k1, k2, k0, k4

	@ What's left is what these four samples add to each other.
	mov	n0, n0, asr #12
	mla	n1, n0, k3, n1
	mla	n2, n0, k1, n2
	mla	n3, n0, k2, n3
	mov	n1, n1, asr #12
	mla	n2, n1, k3, n2
	mla	n3, n1, k1, n3
	mov	n2, n2, asr #12
	mla	n3, n2, k3, n3
	mov	n3, n3, asr #12
	stmia	at!, {n0-n3}
	sub	filter, filter, #64
	subs	groups, groups, #1
	bne	1b
	ldmfd	sp!, {r4-r11, lr}
	bx	lr
	.size silkMouth, . - silkMouth

	.unreq at
	.unreq filter
	.unreq groups
	.unreq n0
	.unreq n1
	.unreq n2
	.unreq n3
	.unreq k0
	.unreq k1
	.unreq k2
	.unreq k3
	.unreq k4
	.unreq x0
	.unreq x1

out	.req r0
in	.req r1
from	.req r2
t0	.req r3
t1	.req r4
t2	.req r5
t3	.req r6
t4	.req r7
w0	.req r8
w1	.req r9
w2	.req r10
w3	.req r11
w4	.req r12
sum	.req lr

@ sum = what's repeated for one sample. new is loaded, and old isn't needed anymore after it.
.macro	repeated new, b, c, d, old
	ldrsh	\new, [from], #2
	mul	sum, \new, t0
	mla	sum, \b, t1, sum
	mla	sum, \c, t2, sum
	mla	sum, \d, t3, sum
	mla	sum, \old, t4, sum
.endm

@ void silkRepeat(s16 *out, const s32 *in, const s16 *from, const s32 *taps, int fives)
.macro	repeat new, b, c, d, old
	repeated \new, \b, \c, \d, \old
	ldr	\old, [in], #4
	add	sum, sum, \old, lsl #10
	add	sum, sum, #2048
	mov	sum, sum, asr #12
	mov	\old, sum, lsl #16
	cmp	sum, \old, asr #16
	movne	\old, #0x7F00
	orrne	\old, \old, #0xFF
	eorne	sum, \old, sum, asr #31
	strh	sum, [out], #2
.endm

	.global silkRepeat
	.type silkRepeat, %function
silkRepeat:
	stmfd	sp!, {r4-r11, lr}
	sub	from, from, #8
	ldmia	r3, {t0-t4}
	ldrsh	w4, [from], #2
	ldrsh	w3, [from], #2
	ldrsh	w2, [from], #2
	ldrsh	w1, [from], #2
1:	repeat	w0, w1, w2, w3, w4
	repeat	w4, w0, w1, w2, w3
	repeat	w3, w4, w0, w1, w2
	repeat	w2, w3, w4, w0, w1
	repeat	w1, w2, w3, w4, w0
	ldr	sum, [sp, #36]
	subs	sum, sum, #1
	str	sum, [sp, #36]
	bne	1b
	ldmfd	sp!, {r4-r11, lr}
	bx	lr
	.size silkRepeat, . - silkRepeat

@ void silkFillGap(s32 *to, const s16 *played, const s16 *from, const s32 *taps)     makes 16
.macro	fill new, b, c, d, old
	repeated \new, \b, \c, \d, \old
	ldrsh	\old, [in], #2
	mov	\old, \old, lsl #2
	sub	\old, \old, sum, asr #10
	str	\old, [out], #4
.endm

	.global silkFillGap
	.type silkFillGap, %function
silkFillGap:
	stmfd	sp!, {r4-r11, lr}
	add	sum, out, #60
	str	sum, [sp, #-4]!
	sub	from, from, #8
	ldmia	r3, {t0-t4}
	ldrsh	w4, [from], #2
	ldrsh	w3, [from], #2
	ldrsh	w2, [from], #2
	ldrsh	w1, [from], #2
1:	fill	w0, w1, w2, w3, w4
	fill	w4, w0, w1, w2, w3
	fill	w3, w4, w0, w1, w2
	fill	w2, w3, w4, w0, w1
	fill	w1, w2, w3, w4, w0
	ldr	sum, [sp]
	cmp	out, sum
	bne	1b
	fill	w0, w1, w2, w3, w4
	add	sp, sp, #4
	ldmfd	sp!, {r4-r11, lr}
	bx	lr
	.size silkFillGap, . - silkFillGap

	.unreq out
	.unreq in
	.unreq from
	.unreq t0
	.unreq t1
	.unreq t2
	.unreq t3
	.unreq t4
	.unreq w0
	.unreq w1
	.unreq w2
	.unreq w3
	.unreq w4
	.unreq sum

@ u64 silkSource(s32 *out, const s16 *pulses, u32 seed, const s32 *values)
@
@ Makes 80 samples. values are for pulses from -4 to 4. The high half of the result isn't 0 if there were others.
	.global silkSource
	.type silkSource, %function
silkSource:
	stmfd	sp!, {r4-r8, lr}
	ldr	r4, =196314165
	ldr	r5, =907633515
	add	r8, r0, #320
	mov	lr, #0
1:
	.rept	4
	ldrsh	r6, [r1], #2
	mla	r12, r2, r4, r5
	add	r7, r6, #4
	cmp	r7, #8
	ldrls	r7, [r3, r7, lsl #2]
	movhi	lr, #1
	cmp	r12, #0
	rsblt	r7, r7, #0
	str	r7, [r0], #4
	add	r2, r12, r6
	.endr
	cmp	r0, r8
	bne	1b
	mov	r0, r2
	mov	r1, lr
	ldmfd	sp!, {r4-r8, lr}
	bx	lr
	.ltorg
	.size silkSource, . - silkSource

@ ---- The range decoder ------------------------------------------------------
@ While these run, range and value are in registers. The rest of struct Reader stays in memory: in, end, range, value, rest.
range	.req r0
value	.req r1
part	.req r2
low	.req r3
high	.req r4
table	.req r5
all	.req r6
at	.req r7
place	.req r8
tables	.req r9
right4	.req r10
right8	.req r11
first	.req r12

reader:	.word	0 @ its address

@ Gets the next byte or two, when range is small. Changes part, low, high and table.
refill:
	ldr	table, reader
	ldr	part, [table]
	ldr	low, [table, #16]
1:	ldr	high, [table, #4]
	cmp	part, high
	movcs	high, #0
	ldrccb	high, [part], #1
	orr	low, high, low, lsl #8
	mvn	low, low, lsr #1
	and	low, low, #255
	add	value, low, value, lsl #8
	bic	value, value, #0x80000000
	mov	low, high
	mov	range, range, lsl #8
	cmp	range, #0x800000
	bls	1b
	str	part, [table]
	str	low, [table, #16]
	bx	lr

@ first = how many of all are in the first half
.macro	split level
	add	table, tables, all, lsl #4
	.if	\level
	add	table, table, #272 * \level
	.endif
	mov	part, range, lsr #8
	mov	first, #0
	mov	high, range
split\@:
	ldrb	low, [table], #1
	mul	low, part, low
	cmp	value, low
	movcc	high, low
	addcc	first, first, #1
	bcc	split\@
	sub	value, value, low
	sub	range, high, low
	cmp	range, #0x800000
	blls	refill
.endm

.macro	two
	split	3
	cmp	first, #0
	strneh	first, [at]
	strneh	at, [place], #2
	subs	all, all, first
	add	at, at, #2
	strneh	all, [at]
	strneh	at, [place], #2
	add	at, at, #2
.endm

four:
	str	lr, [sp, #-4]!
	split	2
	sub	right4, all, first
	movs	all, first
	addeq	at, at, #4
	beq	2f
	two
2:	movs	all, right4
	addeq	at, at, #4
	beq	3f
	two
3:	ldr	pc, [sp], #4

eight:
	str	lr, [sp, #-4]!
	split	1
	sub	right8, all, first
	movs	all, first
	addeq	at, at, #8
	blne	four
	movs	all, right8
	addeq	at, at, #8
	blne	four
	ldr	pc, [sp], #4

@ u16 *silkPulses(Reader *r, s16 *pulses, const u8 *count, u16 *places, const u8 *tables)
@
@ The places are the lowest 16 bits of addresses in pulses, which has to be in IWRAM.
	.global silkPulses
	.type silkPulses, %function
silkPulses:
	stmfd	sp!, {r4-r11, lr}
	str	r0, reader
	mov	at, r1
	mov	place, r3
	ldr	tables, [sp, #36]
	add	r3, r2, #20
	sub	sp, sp, #12 @ the next count, the end of them, and what's in the second half
	stmia	sp, {r2, r3}
	ldr	value, [r0, #12]
	ldr	range, [r0, #8]
1:	ldmia	sp, {r2, r3}
	cmp	r2, r3
	beq	2f
	ldrb	all, [r2], #1
	str	r2, [sp]
	cmp	all, #0
	addeq	at, at, #32
	beq	1b
	b	3f
2:	ldr	r2, reader
	str	range, [r2, #8]
	str	value, [r2, #12]
	mov	r0, place
	add	sp, sp, #12
	ldmfd	sp!, {r4-r11, lr}
	bx	lr
3:	split	0
	sub	lr, all, first
	str	lr, [sp, #8]
	movs	all, first
	addeq	at, at, #16
	blne	eight
	ldr	all, [sp, #8]
	cmp	all, #0
	addeq	at, at, #16
	blne	eight
	b	1b
	.size silkPulses, . - silkPulses

@ void silkSigns(Reader *r, const u16 *places, const u16 *end, const u8 *chance, s16 *pulses)
	.global silkSigns
	.type silkSigns, %function
silkSigns:
	cmp	r1, r2
	bxeq	lr
	stmfd	sp!, {r4-r10, lr}
	str	r0, reader
	mov	r7, r1
	mov	r8, r2
	mov	r9, r3
	ldr	r10, [sp, #32]
	ldr	value, [r0, #12]
	ldr	range, [r0, #8]
1:	ldrh	r6, [r7], #2
	orr	r6, r6, #0x03000000
	sub	low, r6, r10
	ldrb	low, [r9, low, lsr #5]
	mov	part, range, lsr #8
	mul	low, part, low
	cmp	value, low
	movcc	range, low
	subcs	value, value, low
	subcs	range, range, low
	ldrcssh	high, [r6]
	rsbcs	high, high, #0
	strcsh	high, [r6]
	cmp	range, #0x800000
	blls	refill
	cmp	r7, r8
	bne	1b
	ldr	r2, reader
	str	range, [r2, #8]
	str	value, [r2, #12]
	ldmfd	sp!, {r4-r10, lr}
	bx	lr
	.size silkSigns, . - silkSigns
