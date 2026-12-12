/**
 * Code compiler for JIT compiling
 *
 * These functions are handling the collection of the macroblocks to the buffer,
 * the high level optimization of the register flow and the compiling of
 * the macroblocks into PowerPC executable instructions.
 */

#include "sysconfig.h"
#include "sysdeps.h"
#include "options.h"
#include "events.h"
#include "uae_malloc.h"
#include "include/memory.h"
#include "custom.h"
#include "newcpu.h"
#include "compemu.h"
#include "compemu_compiler.h"
#include "compemu_macroblock_structs.h"
#include "debug.h"

/* Number of maximum macroblocks we handle
 * Note: we assume that each instruction consists of 20 macroblocks in average,
 * this might be a wrong assumtion...
 * TODO: is there a better way to handle buffering of macroblocks?
 */
#define MAXMACROBLOCKS (MAXRUN*20)

/* Collection of pre-compiled macroblocks
 */
union comp_compiler_mb_union* macroblocks;

/**
 * Macro for initializing the basic macroblock structure
 * Parameters:
 *   n - name of the new macroblock structure
 *   h - handler function
 *   ir - input registers
 *   or - output registers
 */
#define comp_mb_init(n, h, ir, or) union comp_compiler_mb_union* n = comp_compiler_get_next_macroblock(); if(n == NULL) { comp_compile_error(); return; } n->base.handler=(h); n->base.input_registers=(ir); n->base.output_registers=(or); n->base.name = __func__; n->base.start = NULL; n->base.m68k_ptr = comp_current_m68k_location(); n->base.remove = FALSE;

//Pointer to the end of the macroblock buffer
int macroblock_ptr;

/**
 * Prototypes of the internal macroblock implementation functions
 */
void comp_macroblock_impl_load_register_long(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_load_register_word_extended(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_load_memory_spec(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_load_memory_spec_save_temps(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_load_memory_long(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_load_memory_word(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_load_memory_word_extended(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_load_memory_byte(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_map_physical_mem(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_commit_memory_write(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_save_memory_spec(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_save_memory_long(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_save_memory_word(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_save_memory_word_update(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_save_memory_byte(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_add_with_flags(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_add_register_register(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_add_extended_with_flags(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_add(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_sub(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_sub_with_flags(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_sub_extended_with_flags(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_sub_register_from_immediate(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_add_register_imm(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_add_high_register_imm(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_negate_with_overflow(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_copy_register_long_with_flags(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_copy_register_long(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_opcode_unsupported(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_and_low_register_imm(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_and_high_register_imm(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_and_register_register(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_and_register_complement_register(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_or_low_register_imm(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_or_high_register_imm(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_or_register_register(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_not_or_register_register(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_xor_register_register(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_xor_low_register_imm(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_xor_high_register_imm(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_and_registers(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_multiply_registers(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_multiply_registers_unsigned_high(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_multiply_registers_signed_high(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_copy_nzcv_flags_to_register(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_copy_nz_flags_to_register(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_copy_cv_flags_to_register(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_copy_register_to_cv_flags(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_check_byte_register(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_check_word_register(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_copy_register_word_extended(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_copy_register_byte_extended(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_rotate_and_copy_bits(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_rotate_and_mask_bits(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_rotate_and_mask_bits_register(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_arithmetic_shift_right_register_imm(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_logic_shift_left_register_register(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_logic_shift_right_register_register(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_arithmetic_shift_right_register_register(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_count_leading_zeroes_register(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_arithmetic_left_shift_extract_v_flag(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_shift_extract_c_flag(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_shift_extract_cx_flag(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_save_register_to_context(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_restore_register_from_context(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_set_byte_from_z_flag(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_or_negative_mask_if_n_flag_set(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_convert_ccr_to_internal(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_convert_internal_to_ccr(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_division_32_16bit(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_shift_by_register(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_division_32_32bit(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_division_32_32bit_no_remainder(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_division_64_32bit(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_add_decimal(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_sub_decimal(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_negate_decimal(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_stop(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_nop(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_null_operation(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_load_pc_from_immediate_conditional(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_load_pc_from_immediate_conditional_decrement_register(union comp_compiler_mb_union* mb);
void comp_macroblock_impl_check_word_in_memory(union comp_compiler_mb_union* mb);

/**
 * Prototypes for local helper functions
 */
STATIC_INLINE void helper_access_memory_spec(union comp_compiler_mb_union* mb, int iswrite);
STATIC_INLINE void helper_map_physical_mem(comp_ppc_reg inreg, comp_ppc_reg outreg, comp_ppc_reg tmpreg);
STATIC_INLINE void helper_division_32bit_check(BOOL signed_division, comp_ppc_reg divisor_reg);
STATIC_INLINE void helper_save_nz_flags_from_cr0(void);

/**
 * Allocate macroblock buffer
 *
 * Returns:
 *   TRUE if the allocation was successful, FALSE when failed.
 */
BOOL comp_alloc_macroblock_buffer()
{
	if (!macroblocks)
	{
		macroblocks = xcalloc(MAXMACROBLOCKS, sizeof(union comp_compiler_mb_union));

		write_log("JIT: allocated %d KB macroblock buffer.\n", (sizeof(union comp_compiler_mb_union) * MAXMACROBLOCKS) / 1024);
	}

	return (macroblocks != NULL);
}

/**
 * Free macroblock buffer
 */
void comp_free_macroblock_buffer()
{
	if (macroblocks)
	{
		xfree(macroblocks);
		macroblocks = NULL;

		write_log("JIT: Deallocated macroblock buffer.\n");
	}
}

/**
 * Initialization of the code compiler
 */
void comp_compiler_init()
{
	//Reset actual macroblock pointer
	macroblock_ptr = 0;
}

/**
 * Clean-up for the code compiler
 */
void comp_compiler_done()
{
	//Nothing to do for cleanup right now
}

/**
 * Push a macroblock to the next position of the buffer and increase the buffer top index
 * Parameters:
 *    macroblock - pointer to the macroblock that has to be pushed to buffer
 * Returns:
 *    pointer to the next available macroblock address in the buffer or
 *    null if no free macroblock left.
 * Note:
 *    This function warns the user in the console output when the macroblock array runs out.
 *    The warning is shown only once then it is suppressed.
 */
BOOL macroblock_overflow_warning = TRUE;
union comp_compiler_mb_union* comp_compiler_get_next_macroblock()
{
	if (macroblock_ptr == MAXMACROBLOCKS)
	{
		//Oops, we ran out of the array
		if (macroblock_overflow_warning)
		{
			write_log("Warning: JIT macroblock array ran out of space, your program might be doing something wrong\n");
			macroblock_overflow_warning = FALSE;
		}

		write_jit_log("Warning: JIT macroblock array ran out of space\n");

		return NULL;
	}

	union comp_compiler_mb_union* mb = &macroblocks[macroblock_ptr];
	macroblock_ptr++;

	return mb;
}

/**
 * Optimize the macroblocks in the buffer, the output goes back to the same buffer
 */
void comp_compiler_optimize_macroblocks()
{
	int i;

	//Optimize the compiled code only if it was enabled in the config
	if (!currprefs.compoptim) return;

	//Run thru the collected macroblocks in reverse order and calculate
	//registration usage flags
	union comp_compiler_mb_union* mb = macroblocks + (macroblock_ptr - 1);

	//At the end of the block we depend on all registers and flags, except internal flags
	uae_u64 carry = COMP_COMPILER_MACROBLOCK_REG_ALL;
	uae_u64 flagsin, flagsout;
	char remove;

	for(i = macroblock_ptr; i > 0; i-- , mb--)
	{
		flagsin = (mb->base.input_registers & (~COMP_COMPILER_MACROBLOCK_CONTROL_FLAGS));
		flagsout = (mb->base.output_registers & (~COMP_COMPILER_MACROBLOCK_CONTROL_FLAGS));

		//Remove the registers from the output that is not needed by the following instructions
		flagsout &= carry;

		//If no registers left in the output then this instruction is useless,
		//unless the "no optim" control flag was specified
		remove = mb->base.remove = (flagsout == 0) &&
					(((mb->base.output_registers & COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM) == 0) &&
						((mb->base.input_registers & COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM) == 0));

		//Which registers are not overwritten by this instruction must remain in the carry
		carry &= ~flagsout;

		//Should we keep this macroblock?
		if (!remove)
		{
			//Then add the registers which are required by this instruction to the carry
			carry |= flagsin;
		}

		//This step is only for the debug logging, it can be removed later on
		mb->base.carry_registers = carry;
	}
}

/**
 * Generate the PowerPC native code for the macroblocks in the buffer
 */
void comp_compiler_generate_code()
{
	int i;

	if (macroblock_ptr == 0)
	{
		//There are no macroblocks in the buffer
		write_jit_log("Warning: JIT macroblock array is empty at code generation\n");
		return;
	}

	//Run thru the collected macroblocks and call the code generator handler for each
	union comp_compiler_mb_union* mb = macroblocks;
	for(i = 0; i < macroblock_ptr; i++ , mb++)
	{
		comp_compiler_macroblock_func* handler = mb->base.handler;

		//If there is a handler then call it
		if ((handler) && (!mb->base.remove))
		{
			//Store the start of the compiled code
			mb->base.start = comp_ppc_buffer_top();

			//Call handler
			handler(mb);

			//Store the end of the compiled code
			mb->base.end = comp_ppc_buffer_top();
		}
	}
}

#ifdef JIT_DEBUG
/**
 * Dump the compiled code with the macroblocks to the console
 */
void comp_compiler_debug_dump_compiled()
{
	int i;
	uaecptr nextpc;
	char str[200];
	char inputregs_str[200];
	char outputregs_str[200];
	char carry_str[200];
	uae_u16* prev_68k_inst = NULL;

	//Dump the compiled only if it was enabled in the config
	if (!currprefs.complogcompiled || !currprefs.complog) return;

	//Run thru the collected macroblocks and dump the compiled native code for the
	//console using disassembler routine
	union comp_compiler_mb_union* mb = macroblocks;
	for(i = 0; i < macroblock_ptr; i++ , mb++)
	{
		//Macroblocks won't be listed if there was no corresponding M68k instruction to it
		if (mb->base.m68k_ptr)
		{
			//Is this the same M68k instruction?
			if (prev_68k_inst != mb->base.m68k_ptr)
			{
				//No: dump it
				m68k_disasm_str(str, (uaecptr) mb->base.m68k_ptr, &nextpc, 1);
				write_jit_log("M68k: %s", str);
				prev_68k_inst = mb->base.m68k_ptr;
			}

			//Dump the name of the macroblock (bit of a hack: skip the function suffix)
			write_jit_log("Mblk: %s%s\n", mb->base.name + 21, (mb->base.remove ? " *rem*": ""));
			comp_dump_reg_usage(mb->base.input_registers, inputregs_str, TRUE);
			comp_dump_reg_usage(mb->base.output_registers, outputregs_str, TRUE);
			comp_dump_reg_usage(mb->base.carry_registers, carry_str, FALSE);
			write_jit_log("Flg: %s:%s:%s\n", carry_str, inputregs_str, outputregs_str);

			//Dump disassembled code only if there was a start address for the compiled code
			if (mb->base.start)
			{
				disassemble_compiled(mb->base.start, mb->base.end);
			}
		}
	}
}
#endif

/***********************************************************************
 * Macroblock compiling handlers
 */

/**
 * Macroblock: Unsuppordted opcode interpretive handler callback compiling function
 * Note: this function purges all temporary registers, because it calls
 * an external function.
 * Parameters:
 *    opcode - unsupported opcode number
 */
void comp_macroblock_push_opcode_unsupported(uae_u16 opcode)
{
	//Before the call write back the M68k registers and clear the temp register mapping
	comp_flush_temp_registers(FALSE);

	comp_mb_init(mb,
				comp_macroblock_impl_opcode_unsupported,
				COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM,
				COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM);
	mb->unsupported.opcode = opcode;
}

void comp_macroblock_impl_opcode_unsupported(union comp_compiler_mb_union* mb)
{
	uae_u16 opcode = mb->unsupported.opcode;

	//Compile call to the interpretive emulator
	// ## liw	r3,opcode
	// ## liw	r4,&reg
	// ## liw	r0,inst_func
	// ## mtlr	r0
	// ## blrl
	comp_ppc_liw(PPCR_PARAM1_MAPPED, opcode);
	comp_ppc_liw(PPCR_PARAM2_MAPPED, (uae_u32) &regs);
	comp_ppc_call(PPCR_SPECTMP_MAPPED, (uae_uintptr) cpufunctbl[opcode]);
}


/**
 * Macroblock: Load flags
 * Read the M68k flags from the interpretive emulator's structure into a register
 * We assume the GCC PPC target, there are two fields in the structure: cznv and x
 * These two has to be merged into one register.
 * Have a look on md-ppc-gcc/m68k.h for the details.
 */
void comp_macroblock_push_load_flags()
{
	//TODO: this macroblock is more like a helper function, must be moved out
	comp_tmp_reg* tempreg = comp_allocate_temp_register(NULL, PPC_TMP_REG_NOTUSED_MAPPED);

	//Load flag_struct.cznv to the flags register
	comp_macroblock_push_load_memory_long(
			COMP_COMPILER_MACROBLOCK_REG_NONE,
			COMP_COMPILER_MACROBLOCK_REG_FLAGN | COMP_COMPILER_MACROBLOCK_REG_FLAGZ | COMP_COMPILER_MACROBLOCK_REG_FLAGC | COMP_COMPILER_MACROBLOCK_REG_FLAGV,
			PPCR_FLAGS_MAPPED,
			PPCR_REGS_BASE_MAPPED,
			COMP_GET_OFFSET_IN_REGS(ccrflags.cznv));

	//Load flag_struct.x to a temp register
	comp_macroblock_push_load_memory_long(
			COMP_COMPILER_MACROBLOCK_REG_NONE,
			tempreg->reg_usage_mapping,
			tempreg->mapped_reg_num,
			PPCR_REGS_BASE_MAPPED,
			COMP_GET_OFFSET_IN_REGS(ccrflags.x));

	//Rotate X flag to the position and insert it into the flag register
	comp_macroblock_push_rotate_and_copy_bits(
			tempreg->reg_usage_mapping,
			COMP_COMPILER_MACROBLOCK_REG_FLAGX,
			PPCR_FLAGS_MAPPED,
			tempreg->mapped_reg_num,
			16, 26, 26, FALSE);

	comp_free_temp_register(tempreg);
}

/**
 * Macroblock: Save flags
 * Write the M68k flags from register to the interpretive emulator's structure
 * We assume the GCC PPC target, there are two fields in the structure: cznv and x
 * These two fields both have to be saved, but no other operation is needed to separate the flags.
 * Have a look on md-ppc-gcc/m68k.h for the details.
 * Note: this is the same implementation as comp_ppc_save_flags() function, but
 *       prepares macroblocks instead of direct code emitting.
 */
void comp_macroblock_push_save_flags()
{
	//Save flags register to flag_struct.cznv and avoid optimize away this block
	comp_macroblock_push_save_memory_long(
			COMP_COMPILER_MACROBLOCK_REG_FLAGN | COMP_COMPILER_MACROBLOCK_REG_FLAGZ | COMP_COMPILER_MACROBLOCK_REG_FLAGC | COMP_COMPILER_MACROBLOCK_REG_FLAGV,
			COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM,
			PPCR_FLAGS_MAPPED,
			PPCR_REGS_BASE_MAPPED,
			COMP_GET_OFFSET_IN_REGS(ccrflags.cznv));

	//Save flags register to flag_struct.x and avoid optimize away this block
	//There is a little trick in this: to let us skip the shifting
	//operation, we store the lower half word of the flag register,
	//because X flag should go to the same bit as C flag in the other
	//field (flag_struct.cznv).
	comp_macroblock_push_save_memory_word(
			COMP_COMPILER_MACROBLOCK_REG_FLAGX,
			COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM,
			PPCR_FLAGS_MAPPED,
			PPCR_REGS_BASE_MAPPED,
			COMP_GET_OFFSET_IN_REGS(ccrflags.x));
}

/**
 * Macroblock: Loads the M68k PC
 * Note: this macroblock won't be optimized away.
 * 		 Same implementation as comp_ppc_load_pc() function, but it pushes macroblocks
 * 		 instead of emitting code directly.
 */
void comp_macroblock_push_load_pc(const cpu_history * inst_history)
{
	//TODO: this macroblock is more like a helper function, must be moved out
	comp_tmp_reg* temp_reg = comp_allocate_temp_register(NULL, PPC_TMP_REG_NOTUSED_MAPPED);

	//Load real memory pointer for the executed instruction
	comp_macroblock_push_load_register_long(
			temp_reg->reg_usage_mapping | COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM,
			temp_reg->mapped_reg_num,
			(uae_u32)inst_history->location);

	comp_macroblock_push_save_memory_long(
			temp_reg->reg_usage_mapping,
			COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM,
			temp_reg->mapped_reg_num,
			PPCR_REGS_BASE_MAPPED,
			COMP_GET_OFFSET_IN_REGS(pc_p));

	//Synchronize the executed instruction pointer from the block start to the actual
	comp_macroblock_push_save_memory_long(
			temp_reg->reg_usage_mapping,
			COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM,
			temp_reg->mapped_reg_num,
			PPCR_REGS_BASE_MAPPED,
			COMP_GET_OFFSET_IN_REGS(pc_oldp));

	//Load emulated instruction pointer (PC register)
	comp_macroblock_push_load_register_long(
			temp_reg->reg_usage_mapping | COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM,
			temp_reg->mapped_reg_num,
			(uae_u32)inst_history->pc);

	comp_macroblock_push_save_memory_long(
			temp_reg->reg_usage_mapping,
			COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM,
			temp_reg->mapped_reg_num,
			PPCR_REGS_BASE_MAPPED,
			COMP_GET_OFFSET_IN_REGS(pc));

	comp_free_temp_register(temp_reg);
}

/**
 * Macroblock: compare content of a word-sized data in physical memory to
 * a reference constant word and set consistency error flag if did not match.
 * Parameters:
 *    location - physical memory address
 *    content - reference word for the comparison
 */
void comp_macroblock_push_check_word_in_memory(uae_u16* location, uae_u16 content)
{
	//TODO: this macroblock is more like a helper function, must be moved out
	comp_tmp_reg* tmpreg = comp_allocate_temp_register(NULL, PPC_TMP_REG_NOTUSED_MAPPED);
	comp_tmp_reg* locreg = comp_allocate_temp_register(NULL, PPC_TMP_REG_NOTUSED_MAPPED);

	comp_mb_init(mb,
				comp_macroblock_impl_check_word_in_memory,
				COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM,
				COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM);
	mb->check_word_in_memory.location = (uae_u32) location;
	mb->check_word_in_memory.content = content;
	mb->check_word_in_memory.locreg = locreg->mapped_reg_num;
	mb->check_word_in_memory.tmpreg = tmpreg->mapped_reg_num;

	comp_free_temp_register(tmpreg);
	comp_free_temp_register(locreg);
}

void comp_macroblock_impl_check_word_in_memory(union comp_compiler_mb_union* mb)
{
	comp_ppc_reg locreg = mb->check_word_in_memory.locreg;
	comp_ppc_reg tmpreg = mb->check_word_in_memory.tmpreg;

	//Load address into location register
	comp_ppc_liw(locreg, mb->check_word_in_memory.location);

	//Read word into temp register
	comp_ppc_lhz(tmpreg, 0, locreg);

	//Compare to reference word
	comp_ppc_cmplwi(PPCR_CR_TMP0, tmpreg, mb->check_word_in_memory.content);

	//if it matches then skip to the end
	comp_ppc_bc(PPC_B_CR_TMP0_EQ, 0);

	//Set cache incoherent flag
	comp_ppc_li(tmpreg, -1);
	comp_ppc_stw(tmpreg, COMP_GET_OFFSET_IN_REGS(jit_cache_inconsistent), PPCR_REGS_BASE_MAPPED);

	//Branch target 0 is reached
	comp_ppc_branch_target(0);
}

/**
 * Macroblock: Adds two registers then copies the result into a third and updates all
 * the flags in PPC flag registers (NZCV)
 */
void comp_macroblock_push_add_with_flags(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg1, comp_ppc_reg input_reg2)
{
	comp_mb_init(mb,
				comp_macroblock_impl_add_with_flags,
				regsin, regsout);
	mb->three_regs_opcode.output_reg = output_reg;
	mb->three_regs_opcode.input_reg1 = input_reg1;
	mb->three_regs_opcode.input_reg2 = input_reg2;
}

void comp_macroblock_impl_add_with_flags(union comp_compiler_mb_union* mb)
{
	comp_ppc_addco(
			mb->three_regs_opcode.output_reg,
			mb->three_regs_opcode.input_reg1,
			mb->three_regs_opcode.input_reg2,
			TRUE);
}

/**
 * Macroblock: Adds two registers then copies the result into a third, updates only
 * the flags in PPC flag register for negative and zero (NZ)
 */
void comp_macroblock_push_add_register_register(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg1, comp_ppc_reg input_reg2, BOOL updateflags)
{
	comp_mb_init(mb,
				comp_macroblock_impl_add_register_register,
				regsin, regsout);
	mb->three_regs_opcode_flags.output_reg = output_reg;
	mb->three_regs_opcode_flags.input_reg1 = input_reg1;
	mb->three_regs_opcode_flags.input_reg2 = input_reg2;
	mb->three_regs_opcode_flags.updateflags = updateflags;
}

void comp_macroblock_impl_add_register_register(union comp_compiler_mb_union* mb)
{
	comp_ppc_add(
			mb->three_regs_opcode_flags.output_reg,
			mb->three_regs_opcode_flags.input_reg1,
			mb->three_regs_opcode_flags.input_reg2,
			mb->three_regs_opcode_flags.updateflags);
}

/**
 * Macroblock: Adds two registers plus the C flag then copies the result into a third and updates all
 * the flags in PPC flag registers (NZCV)
 */
void comp_macroblock_push_add_extended_with_flags(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg1, comp_ppc_reg input_reg2)
{
	comp_mb_init(mb,
				comp_macroblock_impl_add_extended_with_flags,
				regsin, regsout);
	mb->three_regs_opcode.output_reg = output_reg;
	mb->three_regs_opcode.input_reg1 = input_reg1;
	mb->three_regs_opcode.input_reg2 = input_reg2;
}

void comp_macroblock_impl_add_extended_with_flags(union comp_compiler_mb_union* mb)
{
	comp_ppc_addeo(
			mb->three_regs_opcode.output_reg,
			mb->three_regs_opcode.input_reg1,
			mb->three_regs_opcode.input_reg2,
			TRUE);
}

/**
 * Macroblock: Adds two registers then copies the result into a third without flag update.
 */
void comp_macroblock_push_add(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg1, comp_ppc_reg input_reg2)
{
	comp_mb_init(mb,
				comp_macroblock_impl_add,
				regsin, regsout);
	mb->three_regs_opcode.output_reg = output_reg;
	mb->three_regs_opcode.input_reg1 = input_reg1;
	mb->three_regs_opcode.input_reg2 = input_reg2;
}

void comp_macroblock_impl_add(union comp_compiler_mb_union* mb)
{
	comp_ppc_add(
			mb->three_regs_opcode.output_reg,
			mb->three_regs_opcode.input_reg1,
			mb->three_regs_opcode.input_reg2,
			FALSE);
}

/**
 * Macroblock: Subtracts a register from another register then copies the result into a third without flag update.
 */
void comp_macroblock_push_sub(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg subtrahend_input_reg1, comp_ppc_reg minuend_input_reg2)
{
	comp_mb_init(mb,
				comp_macroblock_impl_sub,
				regsin, regsout);
	mb->three_regs_opcode.output_reg = output_reg;
	mb->three_regs_opcode.input_reg1 = subtrahend_input_reg1;
	mb->three_regs_opcode.input_reg2 = minuend_input_reg2;
}

void comp_macroblock_impl_sub(union comp_compiler_mb_union* mb)
{
	comp_ppc_subf(
			mb->three_regs_opcode.output_reg,
			mb->three_regs_opcode.input_reg1,
			mb->three_regs_opcode.input_reg2,
			FALSE);
}

/**
 * Macroblock: Subtracts a register from another register then copies
 * the result into a third and updates all the flags in PPC flag registers (NZCVX)
 */
void comp_macroblock_push_sub_with_flags(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg subtrahend_input_reg1, comp_ppc_reg minuend_input_reg2)
{
	comp_mb_init(mb,
				comp_macroblock_impl_sub_with_flags,
				regsin, regsout);
	mb->three_regs_opcode.output_reg = output_reg;
	mb->three_regs_opcode.input_reg1 = subtrahend_input_reg1;
	mb->three_regs_opcode.input_reg2 = minuend_input_reg2;
}

void comp_macroblock_impl_sub_with_flags(union comp_compiler_mb_union* mb)
{
	comp_ppc_subfco(
			mb->three_regs_opcode.output_reg,
			mb->three_regs_opcode.input_reg1,
			mb->three_regs_opcode.input_reg2,
			TRUE);
}

/**
 * Macroblock: Subtracts a register plus the C flag from another register then copies
 * the result into a third and updates all the flags in PPC flag registers (NZCVX)
 */
void comp_macroblock_push_sub_extended_with_flags(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg subtrahend_input_reg1, comp_ppc_reg minuend_input_reg2)
{
	comp_mb_init(mb,
				comp_macroblock_impl_sub_extended_with_flags,
				regsin, regsout);
	mb->three_regs_opcode.output_reg = output_reg;
	mb->three_regs_opcode.input_reg1 = subtrahend_input_reg1;
	mb->three_regs_opcode.input_reg2 = minuend_input_reg2;
}

void comp_macroblock_impl_sub_extended_with_flags(union comp_compiler_mb_union* mb)
{
	comp_ppc_subfeo(
			mb->three_regs_opcode.output_reg,
			mb->three_regs_opcode.input_reg1,
			mb->three_regs_opcode.input_reg2,
			TRUE);
}

/**
 * Macroblock: Subtracts a register from an immediate then copies the result into a second register.
 */
void comp_macroblock_push_sub_register_from_immediate(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg subtrahend_input_reg, uae_u8 minuend_input_imm)
{
	comp_mb_init(mb,
				comp_macroblock_impl_sub_register_from_immediate,
				regsin, regsout);
	mb->two_regs_imm_opcode.output_reg = output_reg;
	mb->two_regs_imm_opcode.input_reg = subtrahend_input_reg;
	mb->two_regs_imm_opcode.immediate = minuend_input_imm;
}

void comp_macroblock_impl_sub_register_from_immediate(union comp_compiler_mb_union* mb)
{
	comp_ppc_subfic(
			mb->two_regs_imm_opcode.output_reg,
			mb->two_regs_imm_opcode.input_reg,
			mb->two_regs_imm_opcode.immediate);
}

/**
 * Macroblock: Copies a long date from a register into another register and updates NZ flags in PPC flag registers
 */
void comp_macroblock_push_copy_register_long_with_flags(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg)
{
	comp_mb_init(mb,
				comp_macroblock_impl_copy_register_long_with_flags,
				regsin,
				regsout | COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGN | COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGZ);
	mb->two_regs_opcode.output_reg = output_reg;
	mb->two_regs_opcode.input_reg = input_reg;
}

void comp_macroblock_impl_copy_register_long_with_flags(union comp_compiler_mb_union* mb)
{
	comp_ppc_mr(mb->two_regs_opcode.output_reg, mb->two_regs_opcode.input_reg, TRUE);
}

/**
 * Macroblock: Copies a register into another register without flag update
 * Note: this function is guaranteed not to allocate a temp register,
 * it is safe to use it for copying a previously not mapped register into a
 * mapped temporary register.
 */
void comp_macroblock_push_copy_register_long(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg)
{
	comp_mb_init(mb,
				comp_macroblock_impl_copy_register_long,
				regsin, regsout);
	mb->two_regs_opcode.output_reg = output_reg;
	mb->two_regs_opcode.input_reg = input_reg;
}

void comp_macroblock_impl_copy_register_long(union comp_compiler_mb_union* mb)
{
	comp_ppc_mr(mb->two_regs_opcode.output_reg, mb->two_regs_opcode.input_reg, FALSE);
}

/**
 * Macroblock: Copies a word data from a register into another register
 */
void comp_macroblock_push_copy_register_word(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg)
{
	comp_macroblock_push_rotate_and_copy_bits(
			regsin,
			regsout,
			output_reg,
			input_reg,
			0, 16, 31, FALSE);
}

/**
 * Macroblock: Copies a byte data from a register into another register
 */
void comp_macroblock_push_copy_register_byte(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg)
{
	comp_macroblock_push_rotate_and_copy_bits(
			regsin,
			regsout,
			output_reg,
			input_reg,
			0, 24, 31, FALSE);
}

/**
 * Macroblock: Loads an immediate longword value into a temporary register
 */
void comp_macroblock_push_load_register_long(uae_u64 regsout, comp_ppc_reg output_reg, uae_u32 imm)
{
	comp_mb_init(mb,
				comp_macroblock_impl_load_register_long,
				COMP_COMPILER_MACROBLOCK_REG_NONE,
				regsout);
	mb->load_register.immediate = imm;
	mb->load_register.output_reg = output_reg;
}

void comp_macroblock_impl_load_register_long(union comp_compiler_mb_union* mb)
{
	comp_ppc_liw(mb->load_register.output_reg, mb->load_register.immediate);
}

/**
 * Macroblock: Loads an immediate word value into a temporary register
 * sign extended to longword
 */
void comp_macroblock_push_load_register_word_extended(uae_u64 regsout, comp_ppc_reg output_reg, uae_u16 imm)
{
	comp_mb_init(mb,
				comp_macroblock_impl_load_register_word_extended,
				COMP_COMPILER_MACROBLOCK_REG_NONE,
				regsout);
	mb->load_register.immediate = imm;
	mb->load_register.output_reg = output_reg;
}

void comp_macroblock_impl_load_register_word_extended(union comp_compiler_mb_union* mb)
{
	comp_ppc_li(mb->load_register.output_reg, (uae_u16)mb->load_register.immediate);
}

/**
 * Macroblock: Loads a longword data from memory into a temporary register
 */
void comp_macroblock_push_load_memory_long(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg base_reg, uae_u16 offset)
{
	comp_mb_init(mb,
				comp_macroblock_impl_load_memory_long,
				regsin, regsout);
	mb->access_memory.offset = offset;
	mb->access_memory.output_reg = output_reg;
	mb->access_memory.base_reg = base_reg;
}

void comp_macroblock_impl_load_memory_long(union comp_compiler_mb_union* mb)
{
	comp_ppc_lwz(mb->access_memory.output_reg, mb->access_memory.offset, mb->access_memory.base_reg);
}

/**
 * Macroblock: Loads a word data from memory into a temporary register
 */
void comp_macroblock_push_load_memory_word(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg base_reg, uae_u16 offset)
{
	comp_mb_init(mb,
				comp_macroblock_impl_load_memory_word,
				regsin, regsout);
	mb->access_memory.offset = offset;
	mb->access_memory.output_reg = output_reg;
	mb->access_memory.base_reg = base_reg;
}

void comp_macroblock_impl_load_memory_word(union comp_compiler_mb_union* mb)
{
	comp_ppc_lhz(mb->access_memory.output_reg, mb->access_memory.offset, mb->access_memory.base_reg);
}

/**
 * Macroblock: Loads a word data from memory into a temporary register,
 * data is sign-extended to longword
 */
void comp_macroblock_push_load_memory_word_extended(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg base_reg, uae_u16 offset)
{
	comp_mb_init(mb,
				comp_macroblock_impl_load_memory_word_extended,
				regsin, regsout);
	mb->access_memory.offset = offset;
	mb->access_memory.output_reg = output_reg;
	mb->access_memory.base_reg = base_reg;
}

void comp_macroblock_impl_load_memory_word_extended(union comp_compiler_mb_union* mb)
{
	comp_ppc_lha(mb->access_memory.output_reg, mb->access_memory.offset, mb->access_memory.base_reg);
}

/**
 * Macroblock: Loads a byte data from memory into a temporary register
 */
void comp_macroblock_push_load_memory_byte(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg base_reg, uae_u16 offset)
{
	comp_mb_init(mb,
				comp_macroblock_impl_load_memory_byte,
				regsin, regsout);
	mb->access_memory.offset = offset;
	mb->access_memory.output_reg = output_reg;
	mb->access_memory.base_reg = base_reg;
}

void comp_macroblock_impl_load_memory_byte(union comp_compiler_mb_union* mb)
{
	comp_ppc_lbz(mb->access_memory.output_reg, mb->access_memory.offset, mb->access_memory.base_reg);
}

/**
 * Macroblock: Saves a longword data from a temporary register into memory
 */
void comp_macroblock_push_save_memory_long(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg source_reg, comp_ppc_reg base_reg, uae_u16 offset)
{
	comp_mb_init(mb,
				comp_macroblock_impl_save_memory_long,
				regsin, regsout);
	mb->access_memory.offset = offset;
	mb->access_memory.output_reg = source_reg;
	mb->access_memory.base_reg = base_reg;
}

void comp_macroblock_impl_save_memory_long(union comp_compiler_mb_union* mb)
{
	comp_ppc_stw(mb->access_memory.output_reg, mb->access_memory.offset, mb->access_memory.base_reg);
}

/**
 * Macroblock: Saves a word data from a temporary register into memory
 */
void comp_macroblock_push_save_memory_word(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg source_reg, comp_ppc_reg base_reg, uae_u16 offset)
{
	comp_mb_init(mb,
				comp_macroblock_impl_save_memory_word,
				regsin, regsout);
	mb->access_memory.offset = offset;
	mb->access_memory.output_reg = source_reg;
	mb->access_memory.base_reg = base_reg;
}

void comp_macroblock_impl_save_memory_word(union comp_compiler_mb_union* mb)
{
	comp_ppc_sth(mb->access_memory.output_reg, mb->access_memory.offset, mb->access_memory.base_reg);
}

/**
 * Macroblock: Saves a word data from a temporary register into memory with updating the register before saving
 */
void comp_macroblock_push_save_memory_word_update(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg source_reg, comp_ppc_reg base_reg, uae_u16 offset)
{
	comp_mb_init(mb,
				comp_macroblock_impl_save_memory_word_update,
				regsin, regsout);
	mb->access_memory.offset = offset;
	mb->access_memory.output_reg = source_reg;
	mb->access_memory.base_reg = base_reg;
}

void comp_macroblock_impl_save_memory_word_update(union comp_compiler_mb_union* mb)
{
	comp_ppc_sthu(mb->access_memory.output_reg, mb->access_memory.offset, mb->access_memory.base_reg);
}

/**
 * Macroblock: Saves a byte data from a temporary register into memory
 */
void comp_macroblock_push_save_memory_byte(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg source_reg, comp_ppc_reg base_reg, uae_u32 offset)
{
	comp_mb_init(mb,
				comp_macroblock_impl_save_memory_byte,
				regsin, regsout);
	mb->access_memory.offset = offset;
	mb->access_memory.output_reg = source_reg;
	mb->access_memory.base_reg = base_reg;
}

void comp_macroblock_impl_save_memory_byte(union comp_compiler_mb_union* mb)
{
	comp_ppc_stb(mb->access_memory.output_reg, mb->access_memory.offset, mb->access_memory.base_reg);
}

/**
 * Macroblock: Loads the physical address of a mapped memory address into a register
 */
STATIC_INLINE void helper_push_map_physical_mem(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg dest_mem_reg, comp_ppc_reg source_reg, uae_u8 mode, uae_u8 count, uae_u8 size)
{
	//TODO: this temp registration allocation must be moved out from the macroblock
	comp_tmp_reg* tmpreg = comp_allocate_temp_register(NULL, PPC_TMP_REG_NOTUSED_MAPPED);

	//Direct memory access works as an optimization barrier: the macroblock
	//depends on every register (except the flags) and is never removed.
	//In special memory mode all temporary registers are flushed before the
	//call to the memory handler, which kept the producers of every register
	//alive. Direct access skips that flush, so any memory access helper that
	//under-declares its input registers (address register, value to store)
	//would let the optimizer remove code whose result is still needed.
	//Declaring all registers as input here gives the same guarantee.
	regsin |= COMP_COMPILER_MACROBLOCK_DIRECT_MEM_BARRIER | COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM;

	if (mode == JIT_MAP_READ && (count == 0 || count * size > 64))
	{
		write_log("JIT error: direct memory read too long: %d x %d bytes\n", count, size);
		abort();
	}

	comp_mb_init(mb,
				comp_macroblock_impl_map_physical_mem,
				regsin, regsout);
	mb->map_physical_mem.output_reg = dest_mem_reg;
	mb->map_physical_mem.input_reg = source_reg;
	mb->map_physical_mem.temp_reg = tmpreg->mapped_reg_num;
	mb->map_physical_mem.mode = mode;
	mb->map_physical_mem.count = count;
	mb->map_physical_mem.size = size;

	comp_free_temp_register(tmpreg);
}

/**
 * Macroblock: Loads the physical address of a mapped memory address into a register
 * without any run time check (the page must be directly accessible).
 */
void comp_macroblock_push_map_physical_mem(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg dest_mem_reg, comp_ppc_reg source_reg)
{
	helper_push_map_physical_mem(regsin, regsout, dest_mem_reg, source_reg, JIT_MAP_PLAIN, 0, 0);
}

/**
 * Macroblock: Loads the physical address for reading "count" elements of "size"
 * bytes from a 68k address. If the page cannot be read directly at run time,
 * the data is read through the memory handlers into a bounce buffer and the
 * output register points to the bounce buffer instead.
 */
void comp_macroblock_push_map_physical_mem_read(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg dest_mem_reg, comp_ppc_reg source_reg, uae_u8 count, uae_u8 size)
{
	helper_push_map_physical_mem(regsin, regsout, dest_mem_reg, source_reg, JIT_MAP_READ, count, size);
}

/**
 * Macroblock: Loads the physical address for writing to a 68k address.
 * If the page cannot be written directly at run time, the output register
 * points to a bounce buffer, and a following commit macroblock
 * (comp_macroblock_push_commit_memory_write) writes the data through the
 * memory handlers. CR7 carries the decision from here to the commit:
 * no code between the two may change CR7.
 */
void comp_macroblock_push_map_physical_mem_write(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg dest_mem_reg, comp_ppc_reg source_reg)
{
	helper_push_map_physical_mem(regsin, regsout, dest_mem_reg, source_reg, JIT_MAP_WRITE, 0, 0);
}

//CR7 equal bit: set when the page needs the slow memory handlers
#define PPC_B_CR7_EQ	0x019E	//BO=01100 (branch if true), BI=30
#define PPC_B_CR7_NE	0x009E	//BO=00100 (branch if false), BI=30

STATIC_INLINE void helper_call_jit_mem_slow_stub(uae_u32 param)
{
	comp_ppc_reg r3 = PPCR_MAPPED_REG(3);

	//Save r3 (the stub saves everything else), call the stub, the parameter
	//word follows the call, the stub returns behind it
	comp_ppc_stw(r3, (uae_u16)(COMP_GET_OFFSET_IN_REGS(jit_mem_save) + 3 * 4), PPCR_REGS_BASE_MAPPED);
	comp_ppc_liw(r3, (uae_u32)jit_mem_slow_stub);
	comp_ppc_call_reg(r3);
	comp_ppc_emit_word(param);
}

STATIC_INLINE void helper_emit_checked_map(comp_ppc_reg inreg, comp_ppc_reg outreg, comp_ppc_reg tmpreg, uae_u8 mode, uae_u8 count, uae_u8 size);

void comp_macroblock_impl_map_physical_mem(union comp_compiler_mb_union* mb)
{
	comp_ppc_reg inreg = mb->map_physical_mem.input_reg;
	comp_ppc_reg outreg = mb->map_physical_mem.output_reg;
	comp_ppc_reg tmpreg = mb->map_physical_mem.temp_reg;
	uae_u8 mode = mb->map_physical_mem.mode;

	if (mode == JIT_MAP_PLAIN)
	{
		helper_map_physical_mem(inreg, outreg, tmpreg);
		return;
	}

	helper_emit_checked_map(inreg, outreg, tmpreg, mode, mb->map_physical_mem.count, mb->map_physical_mem.size);
}

/**
 * Emits the run time checked mapping of a 68k address (see comp_macroblock_push_map_physical_mem_read
 * and _write). Uses the branch references 0 and 1.
 */
STATIC_INLINE void helper_emit_checked_map(comp_ppc_reg inreg, comp_ppc_reg outreg, comp_ppc_reg tmpreg, uae_u8 mode, uae_u8 count, uae_u8 size)
{
	uae_u32 table;

	if (tmpreg.r == 0 || tmpreg.r == inreg.r)
	{
		write_log("JIT error: invalid temporary register for checked memory mapping: r%d (in r%d)\n",
				tmpreg.r, inreg.r);
		abort();
	}

	table = (uae_u32)(mode == JIT_MAP_READ ? jit_direct_read : jit_direct_write);

	//tmp = table[page]  (no R0 usage, see helper_map_physical_mem)
	comp_ppc_rlwinm(tmpreg, inreg, 18, 14, 29, FALSE);
	comp_ppc_addis(tmpreg, tmpreg, (uae_u16)((table + 0x8000) >> 16));
	comp_ppc_lwz(tmpreg, (uae_u16)(table & 0xffff), tmpreg);

	//Directly accessible page? (JIT_DIRECT_NONE == 1)
	comp_ppc_cmplwi(7, tmpreg, 1);
	comp_ppc_bc(PPC_B_CR7_EQ, 0);

	//Fast path: out = in + offset
	comp_ppc_add(outreg, inreg, tmpreg, FALSE);
	comp_ppc_b(0, 1);

	//Slow path
	comp_ppc_branch_target(0);

	//Remember the 68k address
	comp_ppc_stw(inreg, (uae_u16)COMP_GET_OFFSET_IN_REGS(jit_mem_addr), PPCR_REGS_BASE_MAPPED);

	if (mode == JIT_MAP_READ)
	{
		//Read the data through the handlers into the read bounce buffer
		helper_call_jit_mem_slow_stub(JIT_MEM_SLOW_PARAM(0, count, size, 0, 0));

		comp_ppc_addi(outreg, PPCR_REGS_BASE_MAPPED,
				(uae_u16)(COMP_GET_OFFSET_IN_REGS(jit_mem_bounce_rd) + JIT_MEM_BOUNCE_MID));
	}
	else
	{
		//Write into the write bounce buffer, committed later (CR7 EQ is still set)
		comp_ppc_addi(outreg, PPCR_REGS_BASE_MAPPED,
				(uae_u16)(COMP_GET_OFFSET_IN_REGS(jit_mem_bounce_wr) + JIT_MEM_BOUNCE_MID));
	}

	comp_ppc_branch_target(1);
}

/**
 * Macroblock: commits a write prepared by comp_macroblock_push_map_physical_mem_write():
 * if the page was not directly writable then the elements stored in the bounce buffer
 * (offsets first, first + step, ...) are written through the memory handlers.
 */
void comp_macroblock_impl_commit_memory_write(union comp_compiler_mb_union* mb)
{
	//Skip if the write was direct (CR7 EQ clear)
	comp_ppc_bc(PPC_B_CR7_NE, 0);

	helper_call_jit_mem_slow_stub(JIT_MEM_SLOW_PARAM(1,
			mb->commit_memory_write.count, mb->commit_memory_write.size,
			mb->commit_memory_write.first, mb->commit_memory_write.step));

	comp_ppc_branch_target(0);
}

void comp_macroblock_push_commit_memory_write(uae_u8 count, uae_u8 size, int first, int step)
{
	int last = first + (count - 1) * step;

	if (count == 0 || first < -JIT_MEM_BOUNCE_MID || last < -JIT_MEM_BOUNCE_MID ||
			first + size > JIT_MEM_BOUNCE_MID || last + size > JIT_MEM_BOUNCE_MID)
	{
		write_log("JIT error: direct memory write out of bounce buffer: %d x %d, %d/%d\n", count, size, first, step);
		abort();
	}

	comp_mb_init(mb,
				comp_macroblock_impl_commit_memory_write,
				COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM,
				COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM);
	mb->commit_memory_write.count = count;
	mb->commit_memory_write.size = size;
	mb->commit_memory_write.first = (uae_s8)first;
	mb->commit_memory_write.step = (uae_s8)step;
}

/** Macroblock helper: implementation of the physical address mapping
 *  Parameters:
 *     inreg - source 68k address
 *     outreg - output register for the result (physical address)
 *     tmpreg - temporary register for the calculation
 *  Note: inreg and outreg can be the same, but the tmpreg must be an independent
 *  register which is trashed.
 *  R0 is NOT used by this function: inreg and/or outreg may be R0 (PPCR_SPECTMP).
 *  (The previous implementation used R0 for the page index, so an address held
 *  in R0 was overwritten by the index and the result pointed to random memory.)
 */
STATIC_INLINE void helper_map_physical_mem(comp_ppc_reg inreg, comp_ppc_reg outreg, comp_ppc_reg tmpreg)
{
	uae_u32 table = (uae_u32)baseaddr;
	//High part of the table address, adjusted for the sign extended low part
	uae_u16 table_ha = (uae_u16)((table + 0x8000) >> 16);
	uae_u16 table_lo = (uae_u16)(table & 0xffff);

	//tmpreg is overwritten before inreg is used the last time, so they must differ.
	//(tmpreg == outreg is fine.) R0 cannot be the base register of addis/lwz.
	if (tmpreg.r == 0 || tmpreg.r == inreg.r)
	{
		write_log("JIT error: invalid temporary register for physical address mapping: r%d (in r%d, out r%d)\n",
				tmpreg.r, inreg.r, outreg.r);
		abort();
	}

	//Get 64k page index * 4 into the temp reg: rtmp = (inreg >> 14) & 0x3fffc
	comp_ppc_rlwinm(tmpreg, inreg, 18, 14, 29, FALSE);

	//Add the base address array start: rtmp = rtmp + (baseaddr high part)
	comp_ppc_addis(tmpreg, tmpreg, table_ha);

	//Load base address for the memory block: rtmp = baseaddr[page]
	comp_ppc_lwz(tmpreg, table_lo, tmpreg);

	//Sum address and offset to outreg: outreg = inreg + rtmp
	comp_ppc_add(outreg, inreg, tmpreg, FALSE);
}

/**
 * Macroblock: Writes a value into emulated memory from a specified register
 * using the special memory bank handlers.
 * Note: this function purges all temporary registers, because it calls
 * an external function.
 */
void comp_macroblock_push_save_memory_spec(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg source_reg, comp_ppc_reg dest_mem_reg, uae_u8 size)
{
	//Before the call write back the M68k registers and clear the temp register mapping
	//Warning is suppressed, we are in the middle of some instruction compiling.
	//probably there are temporary registers, but we cannot do anything about it
	comp_flush_temp_registers(TRUE);

	comp_mb_init(mb,
				comp_macroblock_impl_save_memory_spec,
				regsin, regsout);
	mb->access_memory_size.base_reg = dest_mem_reg;
	mb->access_memory_size.output_reg = source_reg;
	mb->access_memory_size.size = size;
}

void comp_macroblock_impl_save_memory_spec(union comp_compiler_mb_union* mb)
{
	helper_access_memory_spec(mb, TRUE);
}

/**
 * Macroblock: Reads a value into a specified register from emulated memory
 * using the special memory bank handlers.
 * Note: this function purges all temporary registers, because it calls
 * an external function.
 */
void comp_macroblock_push_load_memory_spec(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg src_mem_reg, comp_ppc_reg dest_reg, uae_u8 size)
{
	//Before the call write back the M68k registers and clear the temp register mapping
	//Warning is suppressed, we are in the middle of some instruction compiling.
	//probably there are temporary registers, but we cannot do anything about it
	comp_flush_temp_registers(TRUE);

	comp_mb_init(mb,
				comp_macroblock_impl_load_memory_spec,
				regsin, regsout);
	mb->access_memory_size.base_reg = src_mem_reg;
	mb->access_memory_size.output_reg = dest_reg;	//Copy the result into this register
	mb->access_memory_size.size = size;
}

void comp_macroblock_impl_load_memory_spec(union comp_compiler_mb_union* mb)
{
	helper_access_memory_spec(mb, FALSE);
}

/**
 * Macroblock: Reads a value into a specified register from emulated memory
 * using the special memory bank handlers.
 * Note: this function preserves all allocated temporary registers,
 * because it calls an external function.
 * If possible then use comp_macroblock_push_load_memory_spec() instead.
 */
void comp_macroblock_push_load_memory_spec_save_temps(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg src_mem_reg, comp_ppc_reg dest_reg, uae_u8 size)
{
	//Save the allocated temporary register, except the destination register
	uae_u32 saved_regs = comp_ppc_save_temp_regs(1 << dest_reg.r);

	comp_mb_init(mb,
				comp_macroblock_impl_load_memory_spec_save_temps,
				regsin, regsout);
	mb->access_memory_size.base_reg = src_mem_reg;
	mb->access_memory_size.output_reg = dest_reg;	//Copy the result into this register
	mb->access_memory_size.size = size;

	//Restore the saved temporary registers
	comp_ppc_restore_temp_regs(saved_regs);
}

void comp_macroblock_impl_load_memory_spec_save_temps(union comp_compiler_mb_union* mb)
{
	helper_access_memory_spec(mb, FALSE);
}

/**
 * Helper function for compiling special memory access
 * Parameters:
 *    mb - pointer to the actual macroblock descriptor
 *    iswrite - if TRUE then it is a write operation otherwise it is read
 */
STATIC_INLINE void helper_access_memory_spec(union comp_compiler_mb_union* mb, int iswrite)
{
	comp_ppc_reg srcreg = mb->access_memory_size.output_reg;
	comp_ppc_reg basereg = mb->access_memory_size.base_reg;
	addrbank refaddrstruct;		//We don't really use this, only for calculating the offsets in the structure
	uae_u16 handleroffset;

	//At this stage all temporary registers are free'd,
	//we need to operate on raw registers without mapping.
	//But we have to be careful not to overwrite the other register
	//while moving registers.

	//Move the output value to R4, but avoid
	//any conflicts with the target address register (only if it is write access)
	if ((srcreg.r != PPCR_PARAM2) && (iswrite))
	{
		//Source register is not R4, we need to move the value
		if (basereg.r != PPCR_PARAM2)
		{
			//We are lucky: the address register is not R4, safe to overwrite
			comp_ppc_mr(PPCR_PARAM2_MAPPED, srcreg, FALSE);
		} else {
			//Oops, the target register is the same as the address register,
			//move the amount thru R0 and move the address to R3
			comp_ppc_mr(PPCR_SPECTMP_MAPPED, srcreg, FALSE);		//R0 = srcreg
			comp_ppc_mr(PPCR_PARAM1_MAPPED, basereg, FALSE);		//R3 = basereg (R4)
			comp_ppc_mr(PPCR_PARAM2_MAPPED, PPCR_SPECTMP_MAPPED, FALSE);	//R4 = R0
			basereg = PPCR_PARAM1_MAPPED;
		}
	}

	//Move the address to R3, if it is not already in that register
	if (basereg.r != PPCR_PARAM1)
	{
		comp_ppc_mr(PPCR_PARAM1_MAPPED, basereg, FALSE);
	}

	//At this point the registers are:
	//R3 = address
	//R4 = value (if it is write access)

	//Get 64k page index into R0: R0 = (inreg >> 14) & 0x3fffc;
	comp_ppc_rlwinm(PPCR_SPECTMP_MAPPED, PPCR_PARAM1_MAPPED, 18, 14, 29, FALSE);

	//Load the mem_banks array address into PPCR_TMP2
	//This is a bit of a hack: we assume that PPCR_TMP2 is neither PPCR_PARAM1 nor PPCR_PARAM2
	//TODO: we could load this from the regs structure
	comp_ppc_liw(PPCR_TMP2_MAPPED, (uae_u32)mem_banks);

	//Load address structure pointer for the memory block to PPCR_TMP2: r5 = r5[r0]
	comp_ppc_lwzx(PPCR_TMP2_MAPPED, PPCR_TMP2_MAPPED, PPCR_SPECTMP_MAPPED);

	//Select the handler according to the size
	switch(mb->access_memory_size.size)
	{
	case 1:
		//Byte
		if (iswrite)
		{
			handleroffset = ((void*)&refaddrstruct.bput) - ((void*)&refaddrstruct);
		} else {
			handleroffset = ((void*)&refaddrstruct.bget) - ((void*)&refaddrstruct);
		}
		break;
	case 2:
		//Word
		if (iswrite)
		{
			handleroffset = ((void*)&refaddrstruct.wput) - ((void*)&refaddrstruct);
		} else {
			handleroffset = ((void*)&refaddrstruct.wget) - ((void*)&refaddrstruct);
		}
		break;
	case 4:
		//Long
		if (iswrite)
		{
			handleroffset = ((void*)&refaddrstruct.lput) - ((void*)&refaddrstruct);
		} else {
			handleroffset = ((void*)&refaddrstruct.lget) - ((void*)&refaddrstruct);
		}
		break;
	default:
		write_log("JIT error: unknown memory write size: %d\n", mb->access_memory_size.size);
		abort();
	}

	//Load the address of the handler to PPCR_TMP2
	comp_ppc_lwz(PPCR_TMP2_MAPPED, handleroffset, PPCR_TMP2_MAPPED);

	//Call handler
	comp_ppc_call_reg(PPCR_TMP2_MAPPED);

	//If it was read access then the result is returned in R3,
	//copy to the specified register if it was not there already
	if ((!iswrite) && (srcreg.r != PPCR_PARAM1))
	{
		comp_ppc_mr(srcreg, PPCR_PARAM1_MAPPED, FALSE);
	}
}

/**
 * Macroblock: OR a 16 bit immediate to the lower half word of a register and put it into a new register
 */
void comp_macroblock_push_or_low_register_imm(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg, uae_u16 imm)
{
	comp_mb_init(mb,
				comp_macroblock_impl_or_low_register_imm,
				regsin, regsout);
	mb->two_regs_imm_opcode.output_reg = output_reg;
	mb->two_regs_imm_opcode.input_reg = input_reg;
	mb->two_regs_imm_opcode.immediate = imm;
}

void comp_macroblock_impl_or_low_register_imm(union comp_compiler_mb_union* mb)
{
	comp_ppc_ori(
			mb->two_regs_imm_opcode.output_reg,
			mb->two_regs_imm_opcode.input_reg,
			mb->two_regs_imm_opcode.immediate);
}

/**
 * Macroblock: OR a 16 bit immediate to the higher half word of a register and put it into a new register
 */
void comp_macroblock_push_or_high_register_imm(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg, uae_u16 imm)
{
	comp_mb_init(mb,
				comp_macroblock_impl_or_high_register_imm,
				regsin, regsout);
	mb->two_regs_imm_opcode.output_reg = output_reg;
	mb->two_regs_imm_opcode.input_reg = input_reg;
	mb->two_regs_imm_opcode.immediate = imm;
}

void comp_macroblock_impl_or_high_register_imm(union comp_compiler_mb_union* mb)
{
	comp_ppc_oris(
			mb->two_regs_imm_opcode.output_reg,
			mb->two_regs_imm_opcode.input_reg,
			mb->two_regs_imm_opcode.immediate);
}

/**
 * Macroblock: OR a register to another register
 */
void comp_macroblock_push_or_register_register(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg1, comp_ppc_reg input_reg2, BOOL updateflags)
{
	comp_mb_init(mb,
				comp_macroblock_impl_or_register_register,
				regsin, regsout);
	mb->three_regs_opcode_flags.output_reg = output_reg;
	mb->three_regs_opcode_flags.input_reg1 = input_reg1;
	mb->three_regs_opcode_flags.input_reg2 = input_reg2;
	mb->three_regs_opcode_flags.updateflags = updateflags;
}

void comp_macroblock_impl_or_register_register(union comp_compiler_mb_union* mb)
{
	comp_ppc_or(
			mb->three_regs_opcode_flags.output_reg,
			mb->three_regs_opcode_flags.input_reg1,
			mb->three_regs_opcode_flags.input_reg2,
			mb->three_regs_opcode_flags.updateflags);
}

/**
 * Macroblock: OR a register to another register
 */
void comp_macroblock_push_not_or_register_register(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg1, comp_ppc_reg input_reg2, BOOL updateflags)
{
	comp_mb_init(mb,
				comp_macroblock_impl_not_or_register_register,
				regsin, regsout);
	mb->three_regs_opcode_flags.output_reg = output_reg;
	mb->three_regs_opcode_flags.input_reg1 = input_reg1;
	mb->three_regs_opcode_flags.input_reg2 = input_reg2;
	mb->three_regs_opcode_flags.updateflags = updateflags;
}

void comp_macroblock_impl_not_or_register_register(union comp_compiler_mb_union* mb)
{
	comp_ppc_nor(
			mb->three_regs_opcode_flags.output_reg,
			mb->three_regs_opcode_flags.input_reg1,
			mb->three_regs_opcode_flags.input_reg2,
			mb->three_regs_opcode_flags.updateflags);
}

/**
 * Macroblock: AND a 16 bit immediate to the lower half word of a register and put it into a new register
 */
void comp_macroblock_push_and_low_register_imm(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg, uae_u16 immediate)
{
	comp_mb_init(mb,
				comp_macroblock_impl_and_low_register_imm,
				regsin, regsout);
	mb->two_regs_imm_opcode.output_reg = output_reg;
	mb->two_regs_imm_opcode.input_reg = input_reg;
	mb->two_regs_imm_opcode.immediate = immediate;
}

void comp_macroblock_impl_and_low_register_imm(union comp_compiler_mb_union* mb)
{
	comp_ppc_andi(
			mb->two_regs_imm_opcode.output_reg,
			mb->two_regs_imm_opcode.input_reg,
			mb->two_regs_imm_opcode.immediate);
}

/**
 * Macroblock: AND a 16 bit immediate to the higher half word of a register and put it into a new register
 */
void comp_macroblock_push_and_high_register_imm(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg, uae_u16 immediate)
{
	comp_mb_init(mb,
				comp_macroblock_impl_and_high_register_imm,
				regsin, regsout);
	mb->two_regs_imm_opcode.output_reg = output_reg;
	mb->two_regs_imm_opcode.input_reg = input_reg;
	mb->two_regs_imm_opcode.immediate = immediate;
}

void comp_macroblock_impl_and_high_register_imm(union comp_compiler_mb_union* mb)
{
	comp_ppc_andis(
			mb->two_regs_imm_opcode.output_reg,
			mb->two_regs_imm_opcode.input_reg,
			mb->two_regs_imm_opcode.immediate);
}

/**
 * Macroblock: AND a register to another register
 */
void comp_macroblock_push_and_register_register(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg1, comp_ppc_reg input_reg2, BOOL updateflags)
{
	comp_mb_init(mb,
				comp_macroblock_impl_and_register_register,
				regsin, regsout);
	mb->three_regs_opcode_flags.output_reg = output_reg;
	mb->three_regs_opcode_flags.input_reg1 = input_reg1;
	mb->three_regs_opcode_flags.input_reg2 = input_reg2;
	mb->three_regs_opcode_flags.updateflags = updateflags;
}

void comp_macroblock_impl_and_register_register(union comp_compiler_mb_union* mb)
{
	comp_ppc_and(
			mb->three_regs_opcode_flags.output_reg,
			mb->three_regs_opcode_flags.input_reg1,
			mb->three_regs_opcode_flags.input_reg2,
			mb->three_regs_opcode_flags.updateflags);
}

/**
 * Macroblock: AND a register to another register's complement
 */
void comp_macroblock_push_and_register_complement_register(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg1, comp_ppc_reg input_compl_reg2, BOOL updateflags)
{
	comp_mb_init(mb,
				comp_macroblock_impl_and_register_complement_register,
				regsin, regsout);
	mb->three_regs_opcode_flags.output_reg = output_reg;
	mb->three_regs_opcode_flags.input_reg1 = input_reg1;
	mb->three_regs_opcode_flags.input_reg2 = input_compl_reg2;
	mb->three_regs_opcode_flags.updateflags = updateflags;
}

void comp_macroblock_impl_and_register_complement_register(union comp_compiler_mb_union* mb)
{
	comp_ppc_andc(
			mb->three_regs_opcode_flags.output_reg,
			mb->three_regs_opcode_flags.input_reg1,
			mb->three_regs_opcode_flags.input_reg2,
			mb->three_regs_opcode_flags.updateflags);
}

/**
 * Macroblock: XOR a register to another register
 */
void comp_macroblock_push_xor_register_register(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg1, comp_ppc_reg input_reg2, BOOL updateflags)
{
	comp_mb_init(mb,
				comp_macroblock_impl_xor_register_register,
				regsin, regsout);
	mb->three_regs_opcode_flags.output_reg = output_reg;
	mb->three_regs_opcode_flags.input_reg1 = input_reg1;
	mb->three_regs_opcode_flags.input_reg2 = input_reg2;
	mb->three_regs_opcode_flags.updateflags = updateflags;
}

void comp_macroblock_impl_xor_register_register(union comp_compiler_mb_union* mb)
{
	comp_ppc_xor(
			mb->three_regs_opcode_flags.output_reg,
			mb->three_regs_opcode_flags.input_reg1,
			mb->three_regs_opcode_flags.input_reg2,
			mb->three_regs_opcode_flags.updateflags);
}

/**
 * Macroblock: XOR an immediate to the low half word of a register
 */
void comp_macroblock_push_xor_low_register_imm(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg, uae_u16 immediate)
{
	comp_mb_init(mb,
				comp_macroblock_impl_xor_low_register_imm,
				regsin, regsout);
	mb->two_regs_imm_opcode.output_reg = output_reg;
	mb->two_regs_imm_opcode.input_reg = input_reg;
	mb->two_regs_imm_opcode.immediate = immediate;
}

void comp_macroblock_impl_xor_low_register_imm(union comp_compiler_mb_union* mb)
{
	comp_ppc_xori(
			mb->two_regs_imm_opcode.output_reg,
			mb->two_regs_imm_opcode.input_reg,
			mb->two_regs_imm_opcode.immediate);
}

/**
 * Macroblock: XOR an immediate to the high half word of a register
 */
void comp_macroblock_push_xor_high_register_imm(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg, uae_u16 immediate)
{
	comp_mb_init(mb,
				comp_macroblock_impl_xor_high_register_imm,
				regsin, regsout);
	mb->two_regs_imm_opcode.output_reg = output_reg;
	mb->two_regs_imm_opcode.input_reg = input_reg;
	mb->two_regs_imm_opcode.immediate = immediate;
}

void comp_macroblock_impl_xor_high_register_imm(union comp_compiler_mb_union* mb)
{
	comp_ppc_xoris(
			mb->two_regs_imm_opcode.output_reg,
			mb->two_regs_imm_opcode.input_reg,
			mb->two_regs_imm_opcode.immediate);
}

/**
 * Macroblock: Add a word immediate to a register and put it into a new register
 * Note: the immediate is sign extended to 32 bit.
 */
void comp_macroblock_push_add_register_imm(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg, uae_u16 imm)
{
	comp_mb_init(mb,
				comp_macroblock_impl_add_register_imm,
				regsin, regsout);
	mb->two_regs_imm_opcode.output_reg = output_reg;
	mb->two_regs_imm_opcode.input_reg = input_reg;
	mb->two_regs_imm_opcode.immediate = imm;
}

void comp_macroblock_impl_add_register_imm(union comp_compiler_mb_union* mb)
{
	comp_ppc_addi(
			mb->two_regs_imm_opcode.output_reg,
			mb->two_regs_imm_opcode.input_reg,
			mb->two_regs_imm_opcode.immediate);
}

/**
 * Macroblock: Add a word immediate to the high half word of a register and
 * put it into a new register
 * Note: the immediate is sign extended to 32 bit.
 */
void comp_macroblock_push_add_high_register_imm(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg, uae_u16 imm)
{
	comp_mb_init(mb,
				comp_macroblock_impl_add_high_register_imm,
				regsin, regsout);
	mb->two_regs_imm_opcode.output_reg = output_reg;
	mb->two_regs_imm_opcode.input_reg = input_reg;
	mb->two_regs_imm_opcode.immediate = imm;
}

void comp_macroblock_impl_add_high_register_imm(union comp_compiler_mb_union* mb)
{
	comp_ppc_addis(
			mb->two_regs_imm_opcode.output_reg,
			mb->two_regs_imm_opcode.input_reg,
			mb->two_regs_imm_opcode.immediate);
}

/**
 * Macroblock: Negate register into another register with overflow flag set.
 */
void comp_macroblock_push_negate_with_overflow(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg, BOOL updateflags)
{
	comp_mb_init(mb,
				comp_macroblock_impl_negate_with_overflow,
				regsin,
				regsout);
	mb->two_regs_opcode_flags.input_reg = input_reg;
	mb->two_regs_opcode_flags.output_reg = output_reg;
	mb->two_regs_opcode_flags.updateflags = updateflags;
}

void comp_macroblock_impl_negate_with_overflow(union comp_compiler_mb_union* mb)
{
	comp_ppc_nego(mb->two_regs_opcode_flags.output_reg, mb->two_regs_opcode_flags.input_reg, mb->two_regs_opcode_flags.updateflags);
}

/**
 * Macroblock: AND a register to another register and put it into a new register
 * Note: the higher half word of the register will be cleared (andi instruction)
 */
void comp_macroblock_push_and_registers(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg1, comp_ppc_reg input_reg2)
{
	comp_mb_init(mb,
				comp_macroblock_impl_and_registers,
				regsin, regsout);
	mb->three_regs_opcode.output_reg = output_reg;
	mb->three_regs_opcode.input_reg1 = input_reg1;
	mb->three_regs_opcode.input_reg2 = input_reg2;
}

void comp_macroblock_impl_and_registers(union comp_compiler_mb_union* mb)
{
	comp_ppc_and(
			mb->three_regs_opcode.output_reg,
			mb->three_regs_opcode.input_reg1,
			mb->three_regs_opcode.input_reg2, FALSE);
}

/**
 * Macroblock: multiply register by another register and set the arithmetic flags if needed
 */
void comp_macroblock_push_multiply_registers(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg1, comp_ppc_reg input_reg2, BOOL updateflags)
{
	comp_mb_init(mb,
				comp_macroblock_impl_multiply_registers,
				regsin, regsout);
	mb->three_regs_opcode_flags.output_reg = output_reg;
	mb->three_regs_opcode_flags.input_reg1 = input_reg1;
	mb->three_regs_opcode_flags.input_reg2 = input_reg2;
	mb->three_regs_opcode_flags.updateflags = updateflags;
}

void comp_macroblock_impl_multiply_registers(union comp_compiler_mb_union* mb)
{
	if (mb->three_regs_opcode_flags.updateflags)
	{
		comp_ppc_mullwo(
				mb->three_regs_opcode_flags.output_reg,
				mb->three_regs_opcode_flags.input_reg1,
				mb->three_regs_opcode_flags.input_reg2,
				TRUE);
	} else {
		comp_ppc_mullw(
				mb->three_regs_opcode_flags.output_reg,
				mb->three_regs_opcode_flags.input_reg1,
				mb->three_regs_opcode_flags.input_reg2,
				FALSE);
	}
}

/**
 * Macroblock: multiply register by another register and set the arithmetic flags if needed,
 * the output is the high 32 bit part of the result.
 */
void comp_macroblock_push_multiply_registers_high(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg1, comp_ppc_reg input_reg2, BOOL is_signed, BOOL updateflags)
{
	if (is_signed)
	{
		comp_mb_init(mb,
					comp_macroblock_impl_multiply_registers_signed_high,
					regsin, regsout);
		mb->three_regs_opcode_flags.output_reg = output_reg;
		mb->three_regs_opcode_flags.input_reg1 = input_reg1;
		mb->three_regs_opcode_flags.input_reg2 = input_reg2;
		mb->three_regs_opcode_flags.updateflags = updateflags;
	} else {
		comp_mb_init(mb,
					comp_macroblock_impl_multiply_registers_unsigned_high,
					regsin, regsout);
		mb->three_regs_opcode_flags.output_reg = output_reg;
		mb->three_regs_opcode_flags.input_reg1 = input_reg1;
		mb->three_regs_opcode_flags.input_reg2 = input_reg2;
		mb->three_regs_opcode_flags.updateflags = updateflags;
	}
}

void comp_macroblock_impl_multiply_registers_unsigned_high(union comp_compiler_mb_union* mb)
{
		comp_ppc_mulhwu(
				mb->three_regs_opcode_flags.output_reg,
				mb->three_regs_opcode_flags.input_reg1,
				mb->three_regs_opcode_flags.input_reg2,
				mb->three_regs_opcode_flags.updateflags);
}

void comp_macroblock_impl_multiply_registers_signed_high(union comp_compiler_mb_union* mb)
{
		comp_ppc_mulhw(
				mb->three_regs_opcode_flags.output_reg,
				mb->three_regs_opcode_flags.input_reg1,
				mb->three_regs_opcode_flags.input_reg2,
				mb->three_regs_opcode_flags.updateflags);
}

/**
 * Macroblock: Copy all (N, Z, C, V) PPC flag registers into a GPR register
 * Note: this macroblock depends on the internal PPC flags: N, Z, C, V
 */
void comp_macroblock_push_copy_nzcv_flags_to_register(uae_u64 regsout, comp_ppc_reg output_reg)
{
	comp_mb_init(mb,
				comp_macroblock_impl_copy_nzcv_flags_to_register,
				COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGN | COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGZ | COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGC | COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGV,
				regsout);
	mb->one_reg_opcode.reg = output_reg;
}

void comp_macroblock_impl_copy_nzcv_flags_to_register(union comp_compiler_mb_union* mb)
{
#ifdef _ARCH_PWR4
	if (mb->one_reg_opcode.reg.r != PPCR_SPECTMP_MAPPED.r) {
		//Copy XER to PPCR_SPECTMP
		comp_ppc_mfxer(PPCR_SPECTMP_MAPPED);
		//Copy CR0 to the output register (N, Z)
		comp_ppc_mfocrf(PPCR_CR_TMP0, mb->one_reg_opcode.reg);
		//Insert the XER bits into the output register (C, V)
		comp_ppc_rlwimi(mb->one_reg_opcode.reg, PPCR_SPECTMP_MAPPED, 24, 8, 11, FALSE);
	} else {
		//Copy XER to the output register
		comp_ppc_mfxer(mb->one_reg_opcode.reg);
		//Insert the XER bits into the output register (C, V)
		comp_ppc_rlwimi(mb->one_reg_opcode.reg, mb->one_reg_opcode.reg, 24, 8, 11, FALSE);
		//Copy the XER bits into CR2
		comp_ppc_mtcrf(PPCR_CR_TMP2, mb->one_reg_opcode.reg);
		//Copy CR0-7 to the output register
		comp_ppc_mfcr(mb->one_reg_opcode.reg);
	}
#else
	//Copy XER to CR2
	comp_ppc_mcrxr(PPCR_CR_TMP2);
	//Copy CR0-7 to the output register
	comp_ppc_mfcr(mb->one_reg_opcode.reg);
#endif
}

/**
 * Macroblock: Copy N and Z PPC flag registers into a GPR register
 * Note: this macroblock depends on the internal PPC flags: N and Z
 */
void comp_macroblock_push_copy_nz_flags_to_register(uae_u64 regsout, comp_ppc_reg output_reg)
{
	comp_mb_init(mb,
				comp_macroblock_impl_copy_nz_flags_to_register,
				COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGN | COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGZ,
				regsout);
	mb->one_reg_opcode.reg = output_reg;
}

void comp_macroblock_impl_copy_nz_flags_to_register(union comp_compiler_mb_union* mb)
{
#ifdef _ARCH_PWR4
	comp_ppc_mfocrf(PPCR_CR_TMP0, mb->one_reg_opcode.reg);
#else
	comp_ppc_mfcr(mb->one_reg_opcode.reg);
#endif
}

/**
 * Macroblock: Copy C and V PPC flag registers into a GPR register
 * Note: this macroblock depends on the internal PPC flags: C and V
 */
void comp_macroblock_push_copy_cv_flags_to_register(uae_u64 regsout, comp_ppc_reg output_reg)
{
	comp_mb_init(mb,
				comp_macroblock_impl_copy_cv_flags_to_register,
				COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGC | COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGV,
				regsout);
	mb->one_reg_opcode.reg = output_reg;
}

void comp_macroblock_impl_copy_cv_flags_to_register(union comp_compiler_mb_union* mb)
{
	comp_ppc_mfxer(mb->one_reg_opcode.reg);
}

/**
 * Macroblock: Copy GPR register to C and V PowerPC flag register (overwrite XER register)
 * Note: this macroblock overwrites these internal PPC flags: C and V,
 * the previous content is not preserved. There is no check for the content in the rest of the register,
 * on some PowerPC implementations masking of the required flags might be needed.
 */
void comp_macroblock_push_copy_register_to_cv_flags(uae_u64 regsin, comp_ppc_reg input_reg)
{
	comp_mb_init(mb,
				comp_macroblock_impl_copy_register_to_cv_flags,
				regsin,
				COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGC | COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGV);
	mb->one_reg_opcode.reg = input_reg;
}

void comp_macroblock_impl_copy_register_to_cv_flags(union comp_compiler_mb_union* mb)
{
	comp_ppc_mtxer(mb->one_reg_opcode.reg);
}

/**
 * Macroblock: Check long-sized register value and set the PPC N and Z flag according
 * to the content of the register half word.
 */
void comp_macroblock_push_check_long_register(uae_u64 regsin, comp_ppc_reg input_reg)
{
	//It is a simple register move with flag checking
	//The target register is irrelevant, so we can use r0
	comp_macroblock_push_copy_register_long_with_flags(
				regsin,
				COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGZ | COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGN,
				PPCR_SPECTMP_MAPPED,
				input_reg);
}

/**
 * Macroblock: Check word-sized register value and set the PPC N and Z flag according
 * to the content of the register half word.
 */
void comp_macroblock_push_check_word_register(uae_u64 regsin, comp_ppc_reg input_reg)
{
	comp_mb_init(mb,
				comp_macroblock_impl_check_word_register,
				regsin,
				COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGZ | COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGN);
	mb->one_reg_opcode.reg = input_reg;
}

void comp_macroblock_impl_check_word_register(union comp_compiler_mb_union* mb)
{
	comp_ppc_extsh(PPCR_SPECTMP_MAPPED, mb->one_reg_opcode.reg, TRUE);
}

/**
 * Macroblock: Sign-extend lower word content of the specified register
 * into another register.
 */
void comp_macroblock_push_copy_register_word_extended(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg, BOOL updateflags)
{
	comp_mb_init(mb,
				comp_macroblock_impl_copy_register_word_extended,
				regsin,
				regsout);
	mb->two_regs_opcode_flags.input_reg = input_reg;
	mb->two_regs_opcode_flags.output_reg = output_reg;
	mb->two_regs_opcode_flags.updateflags = updateflags;
}

void comp_macroblock_impl_copy_register_word_extended(union comp_compiler_mb_union* mb)
{
	comp_ppc_extsh(mb->two_regs_opcode_flags.output_reg, mb->two_regs_opcode_flags.input_reg, mb->two_regs_opcode_flags.updateflags);
}

/**
 * Macroblock: Sign-extend lowest byte content of the specified register
 * into another register.
 */
void comp_macroblock_push_copy_register_byte_extended(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg, BOOL updateflags)
{
	comp_mb_init(mb,
				comp_macroblock_impl_copy_register_byte_extended,
				regsin,
				regsout);
	mb->two_regs_opcode_flags.input_reg = input_reg;
	mb->two_regs_opcode_flags.output_reg = output_reg;
	mb->two_regs_opcode_flags.updateflags = updateflags;
}

void comp_macroblock_impl_copy_register_byte_extended(union comp_compiler_mb_union* mb)
{
	comp_ppc_extsb(mb->two_regs_opcode.output_reg, mb->two_regs_opcode.input_reg, mb->two_regs_opcode_flags.updateflags);
}

/**
 * Macroblock: Check byte-sized register value and set the PPC N and Z flag according
 * to the content of the register half word.
 */
void comp_macroblock_push_check_byte_register(uae_u64 regsin, comp_ppc_reg input_reg)
{
	comp_mb_init(mb,
				comp_macroblock_impl_check_byte_register,
				regsin,
				COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGZ | COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGN);
	mb->one_reg_opcode.reg = input_reg;
}

void comp_macroblock_impl_check_byte_register(union comp_compiler_mb_union* mb)
{
	comp_ppc_extsb(PPCR_SPECTMP_MAPPED, mb->one_reg_opcode.reg, TRUE);
}

/**
 * Macroblock: Rotate and copy specified bits
 * Note: when flag update is specified then the output registers will specify
 * internal flag update
 */
void comp_macroblock_push_rotate_and_copy_bits(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg, uae_u8 shift, uae_u8 maskb, uae_u8 maske, BOOL updateflags)
{
	comp_mb_init(mb,
				comp_macroblock_impl_rotate_and_copy_bits,
				regsin,
				regsout | (updateflags ?
								COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGN | COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGZ :
								COMP_COMPILER_MACROBLOCK_REG_NONE));
	mb->shift_opcode_imm_with_mask.output_reg = output_reg;
	mb->shift_opcode_imm_with_mask.input_reg = input_reg;
	mb->shift_opcode_imm_with_mask.shift = shift;
	mb->shift_opcode_imm_with_mask.begin_mask = maskb;
	mb->shift_opcode_imm_with_mask.end_mask = maske;
	mb->shift_opcode_imm_with_mask.update_flags = updateflags;
}

void comp_macroblock_impl_rotate_and_copy_bits(union comp_compiler_mb_union* mb)
{
	comp_ppc_rlwimi(
			mb->shift_opcode_imm_with_mask.output_reg,
			mb->shift_opcode_imm_with_mask.input_reg,
			mb->shift_opcode_imm_with_mask.shift,
			mb->shift_opcode_imm_with_mask.begin_mask,
			mb->shift_opcode_imm_with_mask.end_mask,
			mb->shift_opcode_imm_with_mask.update_flags);
}

/**
 * Macroblock: Rotate by immediate and mask specified bits
 * Note: when flag update is specified then the output registers will specify
 * internal flag update
 */
void comp_macroblock_push_rotate_and_mask_bits(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg, uae_u8 shift, uae_u8 maskb, uae_u8 maske, BOOL updateflags)
{
	comp_mb_init(mb,
				comp_macroblock_impl_rotate_and_mask_bits,
				regsin,
				regsout | (updateflags ?
								COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGN | COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGZ :
								COMP_COMPILER_MACROBLOCK_REG_NONE));
	mb->shift_opcode_imm_with_mask.output_reg = output_reg;
	mb->shift_opcode_imm_with_mask.input_reg = input_reg;
	mb->shift_opcode_imm_with_mask.shift = shift;
	mb->shift_opcode_imm_with_mask.begin_mask = maskb;
	mb->shift_opcode_imm_with_mask.end_mask = maske;
	mb->shift_opcode_imm_with_mask.update_flags = updateflags;
}

void comp_macroblock_impl_rotate_and_mask_bits(union comp_compiler_mb_union* mb)
{
	comp_ppc_rlwinm(
			mb->shift_opcode_imm_with_mask.output_reg,
			mb->shift_opcode_imm_with_mask.input_reg,
			mb->shift_opcode_imm_with_mask.shift,
			mb->shift_opcode_imm_with_mask.begin_mask,
			mb->shift_opcode_imm_with_mask.end_mask,
			mb->shift_opcode_imm_with_mask.update_flags);
}

/**
 * Macroblock: Rotate by register and mask specified bits
 * Note: when flag update is specified then the output registers will specify
 * internal flag update
 */
void comp_macroblock_push_rotate_and_mask_bits_register(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg, comp_ppc_reg shift_reg, uae_u8 maskb, uae_u8 maske, BOOL updateflags)
{
	comp_mb_init(mb,
				comp_macroblock_impl_rotate_and_mask_bits_register,
				regsin,
				regsout | (updateflags ?
								COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGN | COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGZ :
								COMP_COMPILER_MACROBLOCK_REG_NONE));
	mb->shift_opcode_reg_with_mask.output_reg = output_reg;
	mb->shift_opcode_reg_with_mask.input_reg = input_reg;
	mb->shift_opcode_reg_with_mask.shift_reg = shift_reg;
	mb->shift_opcode_reg_with_mask.begin_mask = maskb;
	mb->shift_opcode_reg_with_mask.end_mask = maske;
	mb->shift_opcode_reg_with_mask.update_flags = updateflags;
}

void comp_macroblock_impl_rotate_and_mask_bits_register(union comp_compiler_mb_union* mb)
{
	comp_ppc_rlwnm(
			mb->shift_opcode_reg_with_mask.output_reg,
			mb->shift_opcode_reg_with_mask.input_reg,
			mb->shift_opcode_reg_with_mask.shift_reg,
			mb->shift_opcode_reg_with_mask.begin_mask,
			mb->shift_opcode_reg_with_mask.end_mask,
			mb->shift_opcode_reg_with_mask.update_flags);
}

/**
 * Macroblock: Arithmetic shift to the right of the register using immediate for the steps
 * Note: when flag update is specified then the output registers will specify
 * internal flag update
 */
void comp_macroblock_push_arithmetic_shift_right_register_imm(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg, uae_u8 shift, BOOL updateflags)
{
	comp_mb_init(mb,
				comp_macroblock_impl_arithmetic_shift_right_register_imm,
				regsin,
				regsout | (updateflags ?
								COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGN | COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGZ :
								COMP_COMPILER_MACROBLOCK_REG_NONE));
	mb->shift_opcode_imm.output_reg = output_reg;
	mb->shift_opcode_imm.input_reg = input_reg;
	mb->shift_opcode_imm.shift = shift;
	mb->shift_opcode_imm.update_flags = updateflags;
}

void comp_macroblock_impl_arithmetic_shift_right_register_imm(union comp_compiler_mb_union* mb)
{
	comp_ppc_srawi(
			mb->shift_opcode_imm.output_reg,
			mb->shift_opcode_imm.input_reg,
			mb->shift_opcode_imm.shift,
			mb->shift_opcode_imm.update_flags);
}

/**
 * Macroblock: Logic shift to the left of the register using a register for the steps
 * Note: when flag update is specified then the output registers will specify
 * internal flag update
 */
void comp_macroblock_push_logic_shift_left_register_register(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg, comp_ppc_reg shift_reg, BOOL updateflags)
{
	comp_mb_init(mb,
				comp_macroblock_impl_logic_shift_left_register_register,
				regsin,
				regsout | (updateflags ?
								COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGN | COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGZ :
								COMP_COMPILER_MACROBLOCK_REG_NONE));
	mb->shift_opcode_reg.output_reg = output_reg;
	mb->shift_opcode_reg.input_reg = input_reg;
	mb->shift_opcode_reg.shift_reg = shift_reg;
	mb->shift_opcode_reg.update_flags = updateflags;
}

void comp_macroblock_impl_logic_shift_left_register_register(union comp_compiler_mb_union* mb)
{
	comp_ppc_slw(
			mb->shift_opcode_reg.output_reg,
			mb->shift_opcode_reg.input_reg,
			mb->shift_opcode_reg.shift_reg,
			mb->shift_opcode_reg.update_flags);
}

/**
 * Macroblock: Logic shift to the right of the register using a register for the steps
 * Note: when flag update is specified then the output registers will specify
 * internal flag update
 */
void comp_macroblock_push_logic_shift_right_register_register(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg, comp_ppc_reg shift_reg, BOOL updateflags)
{
	comp_mb_init(mb,
				comp_macroblock_impl_logic_shift_right_register_register,
				regsin,
				regsout | (updateflags ?
								COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGN | COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGZ :
								COMP_COMPILER_MACROBLOCK_REG_NONE));
	mb->shift_opcode_reg.output_reg = output_reg;
	mb->shift_opcode_reg.input_reg = input_reg;
	mb->shift_opcode_reg.shift_reg = shift_reg;
	mb->shift_opcode_reg.update_flags = updateflags;
}

void comp_macroblock_impl_logic_shift_right_register_register(union comp_compiler_mb_union* mb)
{
	comp_ppc_srw(
			mb->shift_opcode_reg.output_reg,
			mb->shift_opcode_reg.input_reg,
			mb->shift_opcode_reg.shift_reg,
			mb->shift_opcode_reg.update_flags);
}

/**
 * Macroblock: Arithmetic shift to the right of the register using a register for the steps
 * Note: when flag update is specified then the output registers will specify
 * internal flag update
 */
void comp_macroblock_push_arithmetic_shift_right_register_register(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg, comp_ppc_reg shift_reg, BOOL updateflags)
{
	comp_mb_init(mb,
				comp_macroblock_impl_arithmetic_shift_right_register_register,
				regsin,
				regsout | (updateflags ?
								COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGN | COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGZ :
								COMP_COMPILER_MACROBLOCK_REG_NONE));
	mb->shift_opcode_reg.output_reg = output_reg;
	mb->shift_opcode_reg.input_reg = input_reg;
	mb->shift_opcode_reg.shift_reg = shift_reg;
	mb->shift_opcode_reg.update_flags = updateflags;
}

void comp_macroblock_impl_arithmetic_shift_right_register_register(union comp_compiler_mb_union* mb)
{
	comp_ppc_sraw(
			mb->shift_opcode_reg.output_reg,
			mb->shift_opcode_reg.input_reg,
			mb->shift_opcode_reg.shift_reg,
			mb->shift_opcode_reg.update_flags);
}

/**
 * Macroblock: count leading zero bits into a register
 */
void comp_macroblock_push_count_leading_zeroes_register(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg, BOOL updateflags)
{
	comp_mb_init(mb,
				comp_macroblock_impl_count_leading_zeroes_register,
				regsin, regsout);
	mb->two_regs_opcode_flags.output_reg = output_reg;
	mb->two_regs_opcode_flags.input_reg = input_reg;
	mb->two_regs_opcode_flags.updateflags = updateflags;
}

void comp_macroblock_impl_count_leading_zeroes_register(union comp_compiler_mb_union* mb)
{
	comp_ppc_cntlzw(
			mb->two_regs_opcode_flags.output_reg,
			mb->two_regs_opcode_flags.input_reg,
			mb->two_regs_opcode_flags.updateflags);
}

/**
 * Macroblock: Calculate V flag for arithmetic left shift, inserts the V flag directly
 * into the flag emulation register
 */
void comp_macroblock_push_arithmetic_left_shift_extract_v_flag(uae_u64 regsin, comp_ppc_reg input_reg, comp_ppc_reg shift_reg, comp_ppc_reg tmp_reg)
{
	comp_mb_init(mb,
				comp_macroblock_impl_arithmetic_left_shift_extract_v_flag,
				regsin,
				COMP_COMPILER_MACROBLOCK_REG_FLAGV);
	mb->extract_v_flag_arithmetic_left_shift.input_reg = input_reg;
	mb->extract_v_flag_arithmetic_left_shift.shift_reg = shift_reg;
	mb->extract_v_flag_arithmetic_left_shift.temp_reg = tmp_reg;
}

void comp_macroblock_impl_arithmetic_left_shift_extract_v_flag(union comp_compiler_mb_union* mb)
{
	comp_ppc_reg input_reg = mb->extract_v_flag_arithmetic_left_shift.input_reg;
	comp_ppc_reg temp_reg = mb->extract_v_flag_arithmetic_left_shift.temp_reg;
	comp_ppc_reg shift_reg = mb->extract_v_flag_arithmetic_left_shift.shift_reg;

	//Count leading 0 bits to R0
	comp_ppc_cntlzw(PPCR_SPECTMP_MAPPED, input_reg, FALSE);

	//Invert the source register into the temp register
	comp_ppc_nor(temp_reg, input_reg, input_reg, FALSE);

	//Count leading 0 bits again to the temp register
	//(counting leading 1 bits by using the result from the previous inversion)
	comp_ppc_cntlzw(temp_reg, temp_reg, FALSE);

	//Calculate the distance of the first changing bit to temp register,
	//also clear XER[CA] (Carry flag) for the next instruction
	comp_ppc_addc(temp_reg, temp_reg, PPCR_SPECTMP_MAPPED, FALSE);

	//Subtract the number of shifting steps from the calculated distance
	//and decrease it by one (tmpreg = tmpreg - shift - 1).
	//By this we get a negative number if the number of the steps is
	//equal or less than the distance of the first bit change.
	comp_ppc_subfe(temp_reg, shift_reg, temp_reg, FALSE);

	//If the result is negative then the overflow happens while shifting
	//V flag should be set according to the MSB
	comp_ppc_rlwimi(PPCR_FLAGS_MAPPED, temp_reg, 23, 9, 9, FALSE);
}

/**
 * Macroblock: Calculate C flag for shift, inserts the C flag directly
 * into the flag emulation register.
 * If shift equals to 0 and left_shift is TRUE, or shift equals to 32 and left_shift is FALSE,
 * then the C flag cleared (no bit shift was done).
 * Note: this macroblock uses CRF0 for comparison.
 */
void comp_macroblock_push_shift_extract_c_flag(uae_u64 regsin, comp_ppc_reg input_reg, comp_ppc_reg shift_reg, BOOL left_shift)
{
	comp_mb_init(mb,
				comp_macroblock_impl_shift_extract_c_flag,
				//C is only written if the shift is not zero: the previous
				//C value is an input too (keeps the clearing before it)
				regsin | COMP_COMPILER_MACROBLOCK_REG_FLAGC,
				COMP_COMPILER_MACROBLOCK_REG_FLAGC);
	mb->extract_c_flag_shift.input_reg = input_reg;
	mb->extract_c_flag_shift.shift_reg = shift_reg;
	mb->extract_c_flag_shift.left_shift = left_shift;
}

void comp_macroblock_impl_shift_extract_c_flag(union comp_compiler_mb_union* mb)
{
	//Is the shift register equals to zero (left shift) or 32 (right shift)?
	comp_ppc_cmplwi(PPCR_CR_TMP0,
				    mb->extract_c_flag_shift.shift_reg,
				    mb->extract_c_flag_shift.left_shift ? 0 : 32);

	//Then skip the extraction
	comp_ppc_bc(PPC_B_CR_TMP0_EQ, 0);

	//Extract C flag from lowest bit to temp reg
	comp_ppc_rlwnm(PPCR_SPECTMP_MAPPED,
				  mb->extract_c_flag_shift.input_reg,
				  mb->extract_c_flag_shift.shift_reg,
				  0, 31, FALSE);

	//Copy to flag register
	comp_ppc_rlwimi(PPCR_FLAGS_MAPPED,
				  PPCR_SPECTMP_MAPPED,
				  mb->extract_c_flag_shift.left_shift ? 21 : 22,
				  10, 10, FALSE);

	//Branch target 0 is reached
	comp_ppc_branch_target(0);
}

/**
 * Macroblock: Calculate C and X flag for shift, inserts both flags directly
 * into the flag emulation register.
 * If shift equals to 0 and left_shift is TRUE, or shift equals to 32 and left_shift is FALSE,
 * then the C flag cleared (no bit shift was done), X flag will be unchanged.
 * Note: this macroblock uses CRF0 for comparison.
 */
void comp_macroblock_push_shift_extract_cx_flag(uae_u64 regsin, comp_ppc_reg input_reg, comp_ppc_reg shift_reg, BOOL left_shift)
{
	comp_mb_init(mb,
				comp_macroblock_impl_shift_extract_cx_flag,
				//C and X are only written if the shift is not zero: their
				//previous values are inputs too, otherwise the instructions
				//setting them are optimized away
				regsin | COMP_COMPILER_MACROBLOCK_REG_FLAGC | COMP_COMPILER_MACROBLOCK_REG_FLAGX,
				COMP_COMPILER_MACROBLOCK_REG_FLAGC | COMP_COMPILER_MACROBLOCK_REG_FLAGX);
	mb->extract_c_flag_shift.shift_reg = shift_reg;
	mb->extract_c_flag_shift.input_reg = input_reg;
	mb->extract_c_flag_shift.left_shift = left_shift;
}

void comp_macroblock_impl_shift_extract_cx_flag(union comp_compiler_mb_union* mb)
{
	//Is the shift register equals to zero (left shift) or 32 (right shift)?
	comp_ppc_cmplwi(PPCR_CR_TMP0,
				    mb->extract_c_flag_shift.shift_reg,
				    mb->extract_c_flag_shift.left_shift ? 0 : 32);

	//Then skip the extraction
	comp_ppc_bc(PPC_B_CR_TMP0_EQ, 0);

	//Extract C flag from lowest bit to temp reg
	comp_ppc_rlwnm(PPCR_SPECTMP_MAPPED,
				  mb->extract_c_flag_shift.input_reg,
				  mb->extract_c_flag_shift.shift_reg,
				  0, 31, FALSE);

	//Copy to flag register
	comp_ppc_rlwimi(PPCR_FLAGS_MAPPED,
				  PPCR_SPECTMP_MAPPED,
				  mb->extract_c_flag_shift.left_shift ? 21 : 22,
				  10, 10, FALSE);

	//Copy C flag to X flag in flag register
	comp_ppc_rlwimi(PPCR_FLAGS_MAPPED,
					PPCR_FLAGS_MAPPED,
					16, 26, 26, FALSE);

	//Branch target 0 is reached
	comp_ppc_branch_target(0);
}

/**
 * Macroblock: TRAP PPC opcode to the top of the buffer
 * Note: this opcode won't be optimized away
 */
void comp_macroblock_push_stop()
{
	//Registers are not required for input to avoid any interfere with the optimization
	comp_mb_init(mb,
				comp_macroblock_impl_stop,
				COMP_COMPILER_MACROBLOCK_REG_NONE,
				COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM);
}

void comp_macroblock_impl_stop(union comp_compiler_mb_union* mb)
{
	comp_ppc_trap();
}

/**
 * Macroblock: NOP PPC opcode to the top of the buffer, useless instruction just to mark some location in the output
 * Note: this opcode won't be optimized away
 */
void comp_macroblock_push_nop()
{
	//Registers are not required for input to avoid any interfere with the optimization
	comp_mb_init(mb,
				comp_macroblock_impl_nop,
				COMP_COMPILER_MACROBLOCK_REG_NONE,
				COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM);
}

void comp_macroblock_impl_nop(union comp_compiler_mb_union* mb)
{
	comp_ppc_nop();
}

/**
 * Macroblock: null operation.
 * This macroblock has no output in the compiled code, can be used for
 * specific tweaking on the register flow optimizations.
 */
void comp_macroblock_push_null_operation(uae_u64 regsin, uae_u64 regsout)
{
	//There is no real macroblock behind this, only input/output register specification
	comp_mb_init(mb,
				comp_macroblock_impl_null_operation,
				regsin,
				regsout);
}

void comp_macroblock_impl_null_operation(union comp_compiler_mb_union* mb)
{
	//Do nothing
}

/**
 * Macroblock: saves the specified register into the next slot in the Regs structure.
 */
void comp_macroblock_push_save_register_to_context(uae_u64 regsin, comp_ppc_reg input_reg)
{
	int slot = comp_next_free_register_slot();

	//Registers are not required for input to avoid any interfere with the optimization
	comp_mb_init(mb,
				comp_macroblock_impl_save_register_to_context,
				regsin,
				COMP_COMPILER_MACROBLOCK_REG_NONE);
	mb->reg_in_slot.slot = slot;
	mb->reg_in_slot.reg = input_reg;
}

void comp_macroblock_impl_save_register_to_context(union comp_compiler_mb_union* mb)
{
	comp_ppc_stw(mb->reg_in_slot.reg,
					COMP_GET_OFFSET_IN_REGS(regslots) + (mb->reg_in_slot.slot * 4),
					PPCR_REGS_BASE_MAPPED);
}

/**
 * Macroblock: restores the specified register from the last slot in the Regs structure.
 */
void comp_macroblock_push_restore_register_from_context(uae_u64 regsout, comp_ppc_reg output_reg)
{
	int slot = comp_last_register_slot();

	//Registers are not required for input to avoid any interfere with the optimization
	comp_mb_init(mb,
				comp_macroblock_impl_restore_register_from_context,
				COMP_COMPILER_MACROBLOCK_REG_NONE,
				regsout);
	mb->reg_in_slot.slot = slot;
	mb->reg_in_slot.reg = output_reg;
}

void comp_macroblock_impl_restore_register_from_context(union comp_compiler_mb_union* mb)
{
	comp_ppc_lwz(mb->reg_in_slot.reg,
					COMP_GET_OFFSET_IN_REGS(regslots) + (mb->reg_in_slot.slot * 4),
					PPCR_REGS_BASE_MAPPED);
}

/**
 * Macroblock: load the specified 68k address into the PC register.
 * The specified address is in the 68k emulated address space which is translated
 * to the physical memory address and load into the emulated PC register.
 */
void comp_macroblock_push_load_pc_from_register(uae_u64 regsin, comp_ppc_reg address_reg)
{
	//TODO: this macroblock is more like a helper function, must be moved out
	comp_tmp_reg* temp_reg = comp_allocate_temp_register(NULL, PPC_TMP_REG_NOTUSED_MAPPED);

	//TODO: odd address must trigger exception

	//Save it to emulated instruction pointer (PC register)
	comp_macroblock_push_save_memory_long(
			regsin,
			COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM,
			address_reg,
			PPCR_REGS_BASE_MAPPED,
			COMP_GET_OFFSET_IN_REGS(pc));

	//Get memory address into the temp register
	comp_macroblock_push_map_physical_mem(
			regsin,
			temp_reg->reg_usage_mapping,
			temp_reg->mapped_reg_num,
			address_reg);

	//Save physical memory pointer for the executed instruction
	comp_macroblock_push_save_memory_long(
			temp_reg->reg_usage_mapping,
			COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM,
			temp_reg->mapped_reg_num,
			PPCR_REGS_BASE_MAPPED,
			COMP_GET_OFFSET_IN_REGS(pc_p));

	//Synchronize the executed instruction pointer from the block start to the actual
	comp_macroblock_push_save_memory_long(
			temp_reg->reg_usage_mapping,
			COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM,
			temp_reg->mapped_reg_num,
			PPCR_REGS_BASE_MAPPED,
			COMP_GET_OFFSET_IN_REGS(pc_oldp));

	comp_free_temp_register(temp_reg);
}

/**
 * Macroblock: load the specified 68k address into the PC register
 * or do nothing according to the Z flag state.
 * Target address is loaded to the PC when PPC Z flag is set and negate is FALSE or
 * PPC Z flag is not set and negate is TRUE.
 * The specified address is in the 68k emulated address space which is translated
 * to the physical memory address and load into the emulated PC register.
 * Skip address is loaded if the condition was false.
 * This macroblock needs two preallocated temporary registers.
 * Parameters:
 *    target_address - target address for emulated PC if evaluation came up as TRUE
 *    skip_address - skip address for emulated PC if evaluation came up as FALSE
 *    negate - if TRUE then the condition evaluation is negated (will be TRUE if Z flag is FALSE)
 *    address_reg - mapped temporary register for the operation
 *    tmp_reg - mapped temporary register for the operation
 */
void comp_macroblock_push_load_pc_from_immediate_conditional(uae_u32 target_address, uae_u32 skip_address, BOOL negate, comp_ppc_reg address_reg, comp_ppc_reg tmp_reg)
{
	comp_mb_init(mb,
				comp_macroblock_impl_load_pc_from_immediate_conditional,
				COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGZ,
				COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM);
	mb->set_pc_on_z_flag.negate = negate;
	mb->set_pc_on_z_flag.target_address = target_address;
	mb->set_pc_on_z_flag.skip_address = skip_address;
	mb->set_pc_on_z_flag.address_reg = address_reg;
	mb->set_pc_on_z_flag.tmp_reg = tmp_reg;
}

void comp_macroblock_impl_load_pc_from_immediate_conditional(union comp_compiler_mb_union* mb)
{
	comp_ppc_reg address_reg = mb->set_pc_on_z_flag.address_reg;
	comp_ppc_reg tmp_reg = mb->set_pc_on_z_flag.tmp_reg;

	//Condition is evaluated into the CRF0 Z flag by the source address mode handler or
	//any other previous evaluation process.
	//Branch accordingly to the previously calculated flag.
	//If Z flag was set then the condition was evaluated to FALSE.
	//Check negate option and invert the branch instruction if it was set.
	comp_ppc_bc(mb->set_pc_on_z_flag.negate ?
					PPC_B_CR_TMP0_NE : PPC_B_CR_TMP0_EQ, 0);

	//Load target address immediate into the address register
	comp_ppc_liw(address_reg, mb->set_pc_on_z_flag.target_address);

	//Skip to the storing
	comp_ppc_b(0, 1);

	//Branch target #0 reached, set it
	comp_ppc_branch_target(0);

	//Load skip address immediate into the address register
	comp_ppc_liw(address_reg, mb->set_pc_on_z_flag.skip_address);

	//Branch target #1 is reached, set it
	comp_ppc_branch_target(1);

	//Save it to emulated instruction pointer (PC register)
	comp_ppc_stw(address_reg, COMP_GET_OFFSET_IN_REGS(pc), PPCR_REGS_BASE_MAPPED);

	//Get memory address into the address register
	helper_map_physical_mem(address_reg, address_reg, tmp_reg);

	//Save physical memory pointer for the executed instruction
	comp_ppc_stw(address_reg, COMP_GET_OFFSET_IN_REGS(pc_p), PPCR_REGS_BASE_MAPPED);

	//Synchronize the executed instruction pointer from the block start to the actual
	comp_ppc_stw(address_reg, COMP_GET_OFFSET_IN_REGS(pc_oldp), PPCR_REGS_BASE_MAPPED);
}

/**
 * Macroblock: load the specified 68k address into the PC register
 * or do nothing according to the Z flag state and when decremented register reaches -1.
 * Skip address is loaded to the PC when PPC Z flag is not set and negate is FALSE or
 * PPC Z flag is set and negate is TRUE.
 * If the previous condition was FALSE then the specified decrement register will be
 * decremented, Z flag set to TRUE when it reaches -1. Condition is
 * evaluated again, and skip address loaded if Z flag is FALSE or target address otherwise.
 * The specified address is in the 68k emulated address space which is translated
 * to the physical memory address and load into the emulated PC register.
 * Skip address is loaded if the condition was false.
 * This macroblock needs two preallocated temporary registers.
 *
 * Note: if this macroblock seems to be confusing then have a look on
 * the behavior of M68k DBcc.W instruction.
 *
 * Parameters:
 *    regsin - input and output register dependency (register to decrement)
 *    decrement_reg - mapped register to decrement
 *    target_address - target address for emulated PC if evaluation came up as TRUE
 *    skip_address - skip address for emulated PC if evaluation came up as FALSE
 *    negate - if TRUE then the condition evaluation is negated (will be TRUE if Z flag is FALSE)
 *    address_reg - mapped temporary register for the operation
 *    tmp_reg - mapped temporary register for the operation
 */
void comp_macroblock_push_load_pc_from_immediate_conditional_decrement_register(uae_u64 regsin, comp_ppc_reg decrement_reg, uae_u32 target_address, uae_u32 skip_address, BOOL negate, comp_ppc_reg address_reg, comp_ppc_reg tmp_reg)
{
	comp_mb_init(mb,
				comp_macroblock_impl_load_pc_from_immediate_conditional_decrement_register,
				regsin | COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGZ,
				regsin | COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM);
	mb->set_pc_on_z_flag.negate = negate;
	mb->set_pc_on_z_flag.target_address = target_address;
	mb->set_pc_on_z_flag.skip_address = skip_address;
	mb->set_pc_on_z_flag.address_reg = address_reg;
	mb->set_pc_on_z_flag.tmp_reg = tmp_reg;
	mb->set_pc_on_z_flag.decrement_reg = decrement_reg;
}

void comp_macroblock_impl_load_pc_from_immediate_conditional_decrement_register(union comp_compiler_mb_union* mb)
{
	comp_ppc_reg address_reg = mb->set_pc_on_z_flag.address_reg;
	comp_ppc_reg tmp_reg = mb->set_pc_on_z_flag.tmp_reg;
	comp_ppc_reg decrement_reg = mb->set_pc_on_z_flag.decrement_reg;

	//Condition is evaluated into the CRF0 Z flag by the source address mode handler or
	//any other previous evaluation process.
	//Branch accordingly to the previously calculated flag.
	//If Z flag was set then the condition was evaluated to FALSE.
	//Check negate option and invert the branch instruction if it was set.
	comp_ppc_bc(mb->set_pc_on_z_flag.negate ?
					PPC_B_CR_TMP0_EQ : PPC_B_CR_TMP0_NE, 0);

	//Condition evaluated to FALSE, decrement register
	//Word sized operation: mask out lowest word from target register
	//This will also set the Z flag on PPC
	comp_ppc_andi(tmp_reg, decrement_reg, 0xffff);

	//Decrease target register
	comp_ppc_addi(tmp_reg, tmp_reg, -1);

	//Insert result back to source register
	comp_ppc_rlwimi(decrement_reg, tmp_reg, 0, 16, 31, FALSE);

	//Jump if Z flag is set (decremented register was 0 before the operation)
	comp_ppc_bc(PPC_B_CR_TMP0_EQ, 1);

	//Load target address immediate into the address register
	comp_ppc_liw(address_reg, mb->set_pc_on_z_flag.target_address);

	//Skip to the storing
	comp_ppc_b(0, 2);

	//Branch target #1 reached, set it
	comp_ppc_branch_target(1);

	//Branch target #0 reached, set it
	comp_ppc_branch_target(0);

	//Load skip address immediate into the address register
	comp_ppc_liw(address_reg, mb->set_pc_on_z_flag.skip_address);

	//Branch target #2 reached, set it
	comp_ppc_branch_target(2);

	//Save it to emulated instruction pointer (PC register)
	comp_ppc_stw(address_reg, COMP_GET_OFFSET_IN_REGS(pc), PPCR_REGS_BASE_MAPPED);

	//Get memory address into the address register
	helper_map_physical_mem(address_reg, address_reg, tmp_reg);

	//Save physical memory pointer for the executed instruction
	comp_ppc_stw(address_reg, COMP_GET_OFFSET_IN_REGS(pc_p), PPCR_REGS_BASE_MAPPED);

	//Synchronize the executed instruction pointer from the block start to the actual
	comp_ppc_stw(address_reg, COMP_GET_OFFSET_IN_REGS(pc_oldp), PPCR_REGS_BASE_MAPPED);
}

void comp_macroblock_push_set_byte_from_z_flag(uae_u64 regsout, comp_ppc_reg output_reg, BOOL negate)
{
	comp_mb_init(mb,
				comp_macroblock_impl_set_byte_from_z_flag,
				regsout | COMP_COMPILER_MACROBLOCK_INTERNAL_FLAGZ,
				regsout);
	mb->set_byte_from_z_flag.negate = negate;
	mb->set_byte_from_z_flag.output_reg = output_reg;
}

void comp_macroblock_impl_set_byte_from_z_flag(union comp_compiler_mb_union* mb)
{
	comp_ppc_reg output_reg = mb->set_byte_from_z_flag.output_reg;

	//Condition is evaluated into the CRF0 Z flag by the source address mode handler.

	//Set byte to 0 (false) by default
	comp_ppc_rlwinm(output_reg, output_reg, 0, 0, 23, FALSE);

	//Branch accordingly to the previously calculated flag.
	//If Z flag was set then the condition was evaluated to FALSE.
	//Check negate option and invert the branch instruction if it was set.
	comp_ppc_bc(mb->set_byte_from_z_flag.negate ?
					PPC_B_CR_TMP0_NE : PPC_B_CR_TMP0_EQ, 0);

	//Set byte to 0xff (true)
	comp_ppc_ori(output_reg, output_reg, 0xff);

	//Branch target reached, set it
	comp_ppc_branch_target(0);
}

/* This is a very specific macroblock for BFEXTS instruction:
 * inverse of the provided bit mask is or'ed to the target register if the emulated N flag
 * is set.
 * Note: this macroblock uses the spec temp (R0) register.
 * TODO: refactor this macroblock into the instruction without branching, if possible.
 */
void comp_macroblock_push_or_negative_mask_if_n_flag_set(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg mask_reg)
{
	comp_mb_init(mb,
				comp_macroblock_impl_or_negative_mask_if_n_flag_set,
				regsin | COMP_COMPILER_MACROBLOCK_REG_FLAGN,
				regsout);
	mb->two_regs_opcode.input_reg = mask_reg;
	mb->two_regs_opcode.output_reg = output_reg;
}

void comp_macroblock_impl_or_negative_mask_if_n_flag_set(union comp_compiler_mb_union* mb)
{
	//Set the Z flag accordingly to the emulated N flag
	comp_ppc_andis(PPCR_SPECTMP_MAPPED, PPCR_FLAGS_MAPPED, (PPCR_REG_BIT(FLAGBIT_N) >> 16));

	//Branch if N flag was not set
	comp_ppc_bc(PPC_B_CR_TMP0_EQ, 0);

	//Complement-or the mask to the target register
	comp_ppc_orc(mb->two_regs_opcode.output_reg,
					mb->two_regs_opcode.output_reg,
					mb->two_regs_opcode.input_reg,
					FALSE);

	//Branch target reached, set it
	comp_ppc_branch_target(0);
}

/**
 * Converts the CCR (68k flag register) format to the intermediate flag format which can be
 * stored in the PPCR_FLAGS register.
 * The bits which are not involved in the operation will be ignored.
 */
void comp_macroblock_push_convert_ccr_to_internal(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg)
{
	comp_mb_init(mb,
				comp_macroblock_impl_convert_ccr_to_internal,
				regsin,
				regsout);
	mb->two_regs_opcode.input_reg = input_reg;
	mb->two_regs_opcode.output_reg = output_reg;
}

void comp_macroblock_impl_convert_ccr_to_internal(union comp_compiler_mb_union* mb)
{
	comp_ppc_reg input_reg = mb->two_regs_opcode.input_reg;
	comp_ppc_reg output_reg = mb->two_regs_opcode.output_reg;

	//Copy V and C flags to the right place, clear the rest of the bits in the target register
	comp_ppc_rlwinm(output_reg, input_reg, 21, 9, 10, FALSE);

	//Insert the N flag
	comp_ppc_rlwimi(output_reg, input_reg, 28, 0, 0, FALSE);

	//Insert the Z flag
	comp_ppc_rlwimi(output_reg, input_reg, 27, 2, 2, FALSE);

	//Insert the X flag
	comp_ppc_rlwimi(output_reg, input_reg, 1, 26, 26, FALSE);
}

/**
 * Converts the intermediate flag format to the CCR (68k flag register).
 * The bits which are not involved in the operation will be cleared in the target register.
 */
void comp_macroblock_push_convert_internal_to_ccr(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg)
{
	comp_mb_init(mb,
				comp_macroblock_impl_convert_internal_to_ccr,
				regsin,
				regsout);
	mb->two_regs_opcode.input_reg = input_reg;
	mb->two_regs_opcode.output_reg = output_reg;
}

void comp_macroblock_impl_convert_internal_to_ccr(union comp_compiler_mb_union* mb)
{
	comp_ppc_reg input_reg = mb->two_regs_opcode.input_reg;
	comp_ppc_reg output_reg = mb->two_regs_opcode.output_reg;

	//Copy V and C flags to the right place, clear the rest of the bits in the target register
	comp_ppc_rlwinm(output_reg, input_reg, 11, 30, 31, FALSE);

	//Insert the N flag
	comp_ppc_rlwimi(output_reg, input_reg, 4, 28, 28, FALSE);

	//Insert the Z flag
	comp_ppc_rlwimi(output_reg, input_reg, 5, 29, 29, FALSE);

	//Insert the X flag
	comp_ppc_rlwimi(output_reg, input_reg, 31, 27, 27, FALSE);
}

/**
 * Division of 32 bit register by 16 bit register, output is quotient (lower 16 bit) and remainder (higher 16 bit).
 * Flags are also set according to the inputs and result.
 * Division by zero and overflow are executed by the interpreter (exception, undefined flags),
 * see comp_ppc_interpret_and_leave().
 */
void comp_macroblock_push_division_32_16bit(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg dividend_reg, comp_ppc_reg divisor_reg, BOOL signed_division, uae_u32 next_address, uae_u32 next_location)
{
	comp_tmp_reg* tempreg1 = comp_allocate_temp_register(NULL, PPC_TMP_REG_NOTUSED_MAPPED);
	comp_tmp_reg* tempreg2 = comp_allocate_temp_register(NULL, PPC_TMP_REG_NOTUSED_MAPPED);
	comp_tmp_reg* tempreg3 = comp_allocate_temp_register(NULL, PPC_TMP_REG_NOTUSED_MAPPED);

	//The interpreter fallback writes back the registers and the flags: everything before is needed
	comp_mb_init(mb,
				comp_macroblock_impl_division_32_16bit,
				regsin | COMP_COMPILER_MACROBLOCK_REG_ALL,
				regsout | COMP_COMPILER_MACROBLOCK_REG_FLAGN | COMP_COMPILER_MACROBLOCK_REG_FLAGZ | COMP_COMPILER_MACROBLOCK_REG_FLAGC | COMP_COMPILER_MACROBLOCK_REG_FLAGV);
	mb->division_two_reg_opcode.output_reg = output_reg;
	mb->division_two_reg_opcode.dividend_reg = dividend_reg;
	mb->division_two_reg_opcode.divisor_reg = divisor_reg;
	mb->division_two_reg_opcode.signed_division = signed_division;
	mb->division_two_reg_opcode.temp_reg1 = tempreg1->mapped_reg_num;
	mb->division_two_reg_opcode.temp_reg2 = tempreg2->mapped_reg_num;
	mb->division_two_reg_opcode.temp_reg3 = tempreg3->mapped_reg_num;

	//Get the list of mapped registers directly into the list array
	comp_get_changed_mapped_regs_list(mb->division_two_reg_opcode.exception_data.mapped_regs);

	mb->division_two_reg_opcode.exception_data.next_address = next_address;
	mb->division_two_reg_opcode.exception_data.next_location = next_location;
	comp_set_exception_instruction(&mb->division_two_reg_opcode.exception_data, 2);

	comp_free_temp_register(tempreg1);
	comp_free_temp_register(tempreg2);
	comp_free_temp_register(tempreg3);
}

void comp_macroblock_impl_division_32_16bit(union comp_compiler_mb_union* mb)
{
	comp_ppc_reg output_reg = mb->division_two_reg_opcode.output_reg;
	comp_ppc_reg dividend_reg = mb->division_two_reg_opcode.dividend_reg;
	comp_ppc_reg divisor_reg = mb->division_two_reg_opcode.divisor_reg;
	comp_ppc_reg temp_reg1 = mb->division_two_reg_opcode.temp_reg1;
	comp_ppc_reg temp_reg2 = mb->division_two_reg_opcode.temp_reg2;
	comp_ppc_reg temp_reg3 = mb->division_two_reg_opcode.temp_reg3;
	BOOL signed_division = mb->division_two_reg_opcode.signed_division;

	//DIV ends the block (it is marked as a jump): load the next address into PC
	//(the interpreter fallback loads the address of the instruction itself)
	comp_ppc_load_pc(mb->division_two_reg_opcode.exception_data.next_address, mb->division_two_reg_opcode.exception_data.next_location);

	//No mapped register may change before the interpreter fallback.
	//PPC divisions do not trap: divide first, then check the result.
	if (signed_division)
	{
		//temp1 = divisor sign extended, temp2 = quotient
		comp_ppc_extsh(temp_reg1, divisor_reg, FALSE);
		comp_ppc_divwo(temp_reg2, dividend_reg, temp_reg1, FALSE);

		//Spec temp = XER[OV]: division by zero or 0x80000000 / -1
		comp_ppc_mfxer(PPCR_SPECTMP_MAPPED);
		comp_ppc_rlwinm(PPCR_SPECTMP_MAPPED, PPCR_SPECTMP_MAPPED, 2, 31, 31, FALSE);

		//Overflow if the quotient does not fit into a signed word
		comp_ppc_extsh(temp_reg3, temp_reg2, FALSE);
		comp_ppc_xor(temp_reg3, temp_reg3, temp_reg2, FALSE);
		comp_ppc_or(PPCR_SPECTMP_MAPPED, PPCR_SPECTMP_MAPPED, temp_reg3, FALSE);
	} else {
		//temp1 = divisor word, temp2 = quotient
		comp_ppc_andi(temp_reg1, divisor_reg, 0xffff);
		comp_ppc_divwuo(temp_reg2, dividend_reg, temp_reg1, FALSE);

		//Overflow if the quotient does not fit into a word
		comp_ppc_rlwinm(PPCR_SPECTMP_MAPPED, temp_reg2, 16, 16, 31, FALSE);
	}

	//Division by zero: temp3 = 1 if the divisor is zero
	comp_ppc_cntlzw(temp_reg3, temp_reg1, FALSE);
	comp_ppc_rlwinm(temp_reg3, temp_reg3, 27, 31, 31, FALSE);

	//Zero divisor or overflow: let the interpreter do it
	comp_ppc_or(PPCR_SPECTMP_MAPPED, PPCR_SPECTMP_MAPPED, temp_reg3, TRUE);
	comp_ppc_bc(PPC_B_CR_TMP0_NE, 0);

	//Remainder = dividend - quotient * divisor
	comp_ppc_mullw(PPCR_SPECTMP_MAPPED, temp_reg2, temp_reg1, FALSE);
	comp_ppc_subf(PPCR_SPECTMP_MAPPED, PPCR_SPECTMP_MAPPED, dividend_reg, FALSE);

	//Result: quotient in the low word, remainder in the high word
	comp_ppc_mr(output_reg, temp_reg2, FALSE);
	comp_ppc_rlwimi(output_reg, PPCR_SPECTMP_MAPPED, 16, 0, 15, FALSE);

	//Flags: N and Z from the quotient word, V and C cleared, X unchanged
	comp_ppc_andi(PPCR_FLAGS_MAPPED, PPCR_FLAGS_MAPPED, 0xffff);
	comp_ppc_extsh(PPCR_SPECTMP_MAPPED, temp_reg2, TRUE);
	helper_save_nz_flags_from_cr0();

	//Skip the interpreter fallback
	comp_ppc_b(0, 1);

	comp_ppc_branch_target(0);
	comp_ppc_interpret_and_leave(&mb->division_two_reg_opcode.exception_data);

	comp_ppc_branch_target(1);
}

/**
 * Division of 32 bit register by 32 bit register, output is quotient (32 bit quotient register) and remainder (32 bit remainder register).
 * Flags are also set according to the inputs and result.
 * Division by zero and overflow are executed by the interpreter.
 */
void comp_macroblock_push_division_32_32bit(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg quotient_reg, comp_ppc_reg remainder_reg, comp_ppc_reg divisor_reg, BOOL signed_division, uae_u32 next_address, uae_u32 next_location)
{
	comp_tmp_reg* tempreg = comp_allocate_temp_register(NULL, PPC_TMP_REG_NOTUSED_MAPPED);

	comp_mb_init(mb,
				comp_macroblock_impl_division_32_32bit,
				regsin | COMP_COMPILER_MACROBLOCK_REG_ALL,
				regsout | COMP_COMPILER_MACROBLOCK_REG_FLAGN | COMP_COMPILER_MACROBLOCK_REG_FLAGZ | COMP_COMPILER_MACROBLOCK_REG_FLAGC | COMP_COMPILER_MACROBLOCK_REG_FLAGV);
	mb->division_three_reg_opcode.quotient_reg = quotient_reg;
	mb->division_three_reg_opcode.remainder_reg = remainder_reg;
	mb->division_three_reg_opcode.divisor_reg = divisor_reg;
	mb->division_three_reg_opcode.signed_division = signed_division;
	mb->division_three_reg_opcode.temp_reg = tempreg->mapped_reg_num;

	//Get the list of mapped registers directly into the list array
	comp_get_changed_mapped_regs_list(mb->division_three_reg_opcode.exception_data.mapped_regs);

	mb->division_three_reg_opcode.exception_data.next_address = next_address;
	mb->division_three_reg_opcode.exception_data.next_location = next_location;
	comp_set_exception_instruction(&mb->division_three_reg_opcode.exception_data, 4);

	comp_free_temp_register(tempreg);
}

/* Division by zero or (signed) overflow check for the 32 bit divisions:
 * branches to target #0 if the interpreter must execute the instruction. */
STATIC_INLINE void helper_division_32bit_check(BOOL signed_division, comp_ppc_reg divisor_reg)
{
	if (signed_division)
	{
		//XER[OV]: division by zero or 0x80000000 / -1
		comp_ppc_mfxer(PPCR_SPECTMP_MAPPED);
		comp_ppc_rlwinm(PPCR_SPECTMP_MAPPED, PPCR_SPECTMP_MAPPED, 2, 31, 31, TRUE);
	} else {
		//Unsigned: only the division by zero
		comp_ppc_cntlzw(PPCR_SPECTMP_MAPPED, divisor_reg, FALSE);
		comp_ppc_rlwinm(PPCR_SPECTMP_MAPPED, PPCR_SPECTMP_MAPPED, 27, 31, 31, TRUE);
	}
	comp_ppc_bc(PPC_B_CR_TMP0_NE, 0);
}

void comp_macroblock_impl_division_32_32bit(union comp_compiler_mb_union* mb)
{
	comp_ppc_reg quotient_reg = mb->division_three_reg_opcode.quotient_reg;
	comp_ppc_reg divisor_reg = mb->division_three_reg_opcode.divisor_reg;
	comp_ppc_reg remainder_reg = mb->division_three_reg_opcode.remainder_reg;
	comp_ppc_reg temp_reg = mb->division_three_reg_opcode.temp_reg;
	BOOL signed_division = mb->division_three_reg_opcode.signed_division;

	//DIV ends the block (it is marked as a jump): load the next address into PC
	comp_ppc_load_pc(mb->division_three_reg_opcode.exception_data.next_address, mb->division_three_reg_opcode.exception_data.next_location);

	//Quotient into the temp register, the quotient register holds the dividend
	if (signed_division)
		comp_ppc_divwo(temp_reg, quotient_reg, divisor_reg, FALSE);
	else
		comp_ppc_divwuo(temp_reg, quotient_reg, divisor_reg, FALSE);

	helper_division_32bit_check(signed_division, divisor_reg);

	//Remainder = dividend - quotient * divisor (before the divisor or the dividend is overwritten)
	comp_ppc_mullw(PPCR_SPECTMP_MAPPED, temp_reg, divisor_reg, FALSE);
	comp_ppc_subf(PPCR_SPECTMP_MAPPED, PPCR_SPECTMP_MAPPED, quotient_reg, FALSE);

	//Remainder first: the quotient wins if both are the same register (as the interpreter)
	comp_ppc_mr(remainder_reg, PPCR_SPECTMP_MAPPED, FALSE);
	comp_ppc_mr(quotient_reg, temp_reg, FALSE);

	//Flags: N and Z from the quotient, V and C cleared, X unchanged
	comp_ppc_andi(PPCR_FLAGS_MAPPED, PPCR_FLAGS_MAPPED, 0xffff);
	comp_ppc_mr(PPCR_SPECTMP_MAPPED, temp_reg, TRUE);
	helper_save_nz_flags_from_cr0();

	//Skip the interpreter fallback
	comp_ppc_b(0, 1);

	comp_ppc_branch_target(0);
	comp_ppc_interpret_and_leave(&mb->division_three_reg_opcode.exception_data);

	comp_ppc_branch_target(1);
}

/**
 * Division of 32 bit register by 32 bit register, output is quotient (32 bit quotient register).
 * Flags are also set according to the inputs and result.
 * Division by zero and overflow are executed by the interpreter.
 */
void comp_macroblock_push_division_32_32bit_no_remainder(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg quotient_reg, comp_ppc_reg divisor_reg, BOOL signed_division, uae_u32 next_address, uae_u32 next_location)
{
	comp_tmp_reg* tempreg = comp_allocate_temp_register(NULL, PPC_TMP_REG_NOTUSED_MAPPED);

	comp_mb_init(mb,
				comp_macroblock_impl_division_32_32bit_no_remainder,
				regsin | COMP_COMPILER_MACROBLOCK_REG_ALL,
				regsout | COMP_COMPILER_MACROBLOCK_REG_FLAGN | COMP_COMPILER_MACROBLOCK_REG_FLAGZ | COMP_COMPILER_MACROBLOCK_REG_FLAGC | COMP_COMPILER_MACROBLOCK_REG_FLAGV);

	//Two register descriptor is hijacked a bit: only the needed fields are populated *tsk... tsk...*
	mb->division_two_reg_opcode.output_reg = quotient_reg;
	mb->division_two_reg_opcode.divisor_reg = divisor_reg;
	mb->division_two_reg_opcode.signed_division = signed_division;
	mb->division_two_reg_opcode.temp_reg1 = tempreg->mapped_reg_num;

	//Get the list of mapped registers directly into the list array
	comp_get_changed_mapped_regs_list(mb->division_two_reg_opcode.exception_data.mapped_regs);

	mb->division_two_reg_opcode.exception_data.next_address = next_address;
	mb->division_two_reg_opcode.exception_data.next_location = next_location;
	comp_set_exception_instruction(&mb->division_two_reg_opcode.exception_data, 4);

	comp_free_temp_register(tempreg);
}

void comp_macroblock_impl_division_32_32bit_no_remainder(union comp_compiler_mb_union* mb)
{
	comp_ppc_reg quotient_reg = mb->division_two_reg_opcode.output_reg;
	comp_ppc_reg divisor_reg = mb->division_two_reg_opcode.divisor_reg;
	comp_ppc_reg temp_reg = mb->division_two_reg_opcode.temp_reg1;
	BOOL signed_division = mb->division_two_reg_opcode.signed_division;

	//DIV ends the block (it is marked as a jump): load the next address into PC
	comp_ppc_load_pc(mb->division_two_reg_opcode.exception_data.next_address, mb->division_two_reg_opcode.exception_data.next_location);

	//Quotient into the temp register, the quotient register holds the dividend
	if (signed_division)
		comp_ppc_divwo(temp_reg, quotient_reg, divisor_reg, FALSE);
	else
		comp_ppc_divwuo(temp_reg, quotient_reg, divisor_reg, FALSE);

	helper_division_32bit_check(signed_division, divisor_reg);

	comp_ppc_mr(quotient_reg, temp_reg, FALSE);

	//Flags: N and Z from the quotient, V and C cleared, X unchanged
	comp_ppc_andi(PPCR_FLAGS_MAPPED, PPCR_FLAGS_MAPPED, 0xffff);
	comp_ppc_mr(PPCR_SPECTMP_MAPPED, temp_reg, TRUE);
	helper_save_nz_flags_from_cr0();

	//Skip the interpreter fallback
	comp_ppc_b(0, 1);

	comp_ppc_branch_target(0);
	comp_ppc_interpret_and_leave(&mb->division_two_reg_opcode.exception_data);

	comp_ppc_branch_target(1);
}

/**
 * Division of 64 bit register by 32 bit register, output is quotient (32 bit quotient register) and remainder (32 bit remainder register).
 * Flags are also set according to the inputs and result.
 * Division by zero and overflow are executed by the interpreter.
 */
void comp_macroblock_push_division_64_32bit(uae_u64 regsin, uae_u64 regsout, int dividend_high_reg_num, int dividend_low_reg_num, comp_ppc_reg divisor_reg, BOOL signed_division, uae_u32 next_address, uae_u32 next_location)
{
	//TODO: get rid of the external function calling and the flushing of temporary registers for the 64 bit division
	//Flush temporary registers
	comp_flush_temp_registers(TRUE);

	comp_mb_init(mb,
				comp_macroblock_impl_division_64_32bit,
				regsin | COMP_COMPILER_MACROBLOCK_REG_ALL,
				regsout | COMP_COMPILER_MACROBLOCK_REG_FLAGN | COMP_COMPILER_MACROBLOCK_REG_FLAGZ | COMP_COMPILER_MACROBLOCK_REG_FLAGC | COMP_COMPILER_MACROBLOCK_REG_FLAGV);

	mb->division_64_bit_opcode.dividend_high_reg_num = dividend_high_reg_num;
	mb->division_64_bit_opcode.dividend_low_reg_num = dividend_low_reg_num;
	mb->division_64_bit_opcode.divisor_reg = divisor_reg;
	mb->division_64_bit_opcode.signed_division = signed_division;

	//The list of mapped registers will be empty, but we still need it anyway
	comp_get_changed_mapped_regs_list(mb->division_64_bit_opcode.exception_data.mapped_regs);

	mb->division_64_bit_opcode.exception_data.next_address = next_address;
	mb->division_64_bit_opcode.exception_data.next_location = next_location;
	comp_set_exception_instruction(&mb->division_64_bit_opcode.exception_data, 4);
}

void comp_macroblock_impl_division_64_32bit(union comp_compiler_mb_union* mb)
{
	comp_ppc_reg divisor_reg = mb->division_64_bit_opcode.divisor_reg;
	int dividend_high_reg_num = mb->division_64_bit_opcode.dividend_high_reg_num;
	int dividend_low_reg_num = mb->division_64_bit_opcode.dividend_low_reg_num;
	BOOL signed_division = mb->division_64_bit_opcode.signed_division;

	//DIV ends the block (it is marked as a jump): load the next address into PC
	comp_ppc_load_pc(mb->division_64_bit_opcode.exception_data.next_address, mb->division_64_bit_opcode.exception_data.next_location);

	//Copy divisor into param #1 register, division by zero goes to the interpreter
	comp_ppc_mr(PPCR_PARAM1_MAPPED, divisor_reg, TRUE);
	comp_ppc_bc(PPC_B_CR_TMP0_EQ, 0);

	//Load the dividend register numbers into param #2 (high) and #3 (low)
	comp_ppc_li(PPCR_PARAM2_MAPPED, dividend_high_reg_num);
	comp_ppc_li(PPCR_PARAM3_MAPPED, dividend_low_reg_num);

	//Call external division function (it changes the registers only if there was no overflow)
	comp_ppc_call(PPCR_SPECTMP_MAPPED, signed_division ? (uae_uintptr)comp_signed_divide_64_bit : (uae_uintptr)comp_unsigned_divide_64_bit);

	//Returned: if non-zero then overflow has happened, the interpreter does it
	comp_ppc_mr(PPCR_PARAM1_MAPPED, PPCR_PARAM1_MAPPED, TRUE);
	comp_ppc_bc(PPC_B_CR_TMP0_NE, 1);

	//Flags: N and Z from the quotient, V and C cleared, X unchanged
	comp_ppc_andi(PPCR_FLAGS_MAPPED, PPCR_FLAGS_MAPPED, 0xffff);
	comp_ppc_lwz(PPCR_SPECTMP_MAPPED, dividend_low_reg_num * 4, PPCR_REGS_BASE_MAPPED);
	comp_ppc_mr(PPCR_SPECTMP_MAPPED, PPCR_SPECTMP_MAPPED, TRUE);
	helper_save_nz_flags_from_cr0();

	//Skip the interpreter fallback
	comp_ppc_b(0, 2);

	comp_ppc_branch_target(0);
	comp_ppc_branch_target(1);
	comp_ppc_interpret_and_leave(&mb->division_64_bit_opcode.exception_data);

	comp_ppc_branch_target(2);
}

/* Copies N and Z from CR0 into the flags register (uses the spec temp register) */
STATIC_INLINE void helper_save_nz_flags_from_cr0(void)
{
#ifdef _ARCH_PWR4
	comp_ppc_mfocrf(PPCR_CR_TMP0, PPCR_SPECTMP_MAPPED);
#else
	comp_ppc_mfcr(PPCR_SPECTMP_MAPPED);
#endif
	comp_ppc_rlwimi(PPCR_FLAGS_MAPPED, PPCR_SPECTMP_MAPPED, 0, 0, 2, FALSE);
}

/**
 * Shift or rotate a register by the count in another register (ASL, ASR, LSL, LSR, ROL, ROR, ROXL, ROXR Dx,Dy)
 * with the flags, as the interpreter: the count is taken modulo 64, counts of the operand size
 * and more are handled, zero count clears C (ROXL/ROXR: C = X) and leaves X unchanged.
 * Parameters:
 *    dest_reg - mapped operand register (the result goes to the low byte/word/long)
 *    count_reg - mapped register with the count
 *    size - operand size: 1, 2 or 4
 *    type - COMP_SHIFT_... operation
 */
void comp_macroblock_push_shift_by_register(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg dest_reg, comp_ppc_reg count_reg, int size, int type)
{
	comp_tmp_reg* tempc = comp_allocate_temp_register(NULL, PPC_TMP_REG_NOTUSED_MAPPED);
	comp_tmp_reg* temp1 = comp_allocate_temp_register(NULL, PPC_TMP_REG_NOTUSED_MAPPED);
	comp_tmp_reg* temp2 = comp_allocate_temp_register(NULL, PPC_TMP_REG_NOTUSED_MAPPED);
	comp_tmp_reg* temp3 = comp_allocate_temp_register(NULL, PPC_TMP_REG_NOTUSED_MAPPED);
	uae_u64 flags_out = COMP_COMPILER_MACROBLOCK_REG_FLAGN | COMP_COMPILER_MACROBLOCK_REG_FLAGZ | COMP_COMPILER_MACROBLOCK_REG_FLAGV | COMP_COMPILER_MACROBLOCK_REG_FLAGC;
	uae_u64 flags_in = COMP_COMPILER_MACROBLOCK_REG_NONE;

	//X is changed only for non-zero counts (not at all by ROL/ROR), ROXL/ROXR read it
	if (type != COMP_SHIFT_ROL && type != COMP_SHIFT_ROR)
	{
		flags_out |= COMP_COMPILER_MACROBLOCK_REG_FLAGX;
		flags_in |= COMP_COMPILER_MACROBLOCK_REG_FLAGX;
	}

	comp_mb_init(mb,
				comp_macroblock_impl_shift_by_register,
				regsin | flags_in,
				regsout | flags_out);
	mb->shift_by_register.dest_reg = dest_reg;
	mb->shift_by_register.count_reg = count_reg;
	mb->shift_by_register.temp_count = tempc->mapped_reg_num;
	mb->shift_by_register.temp1 = temp1->mapped_reg_num;
	mb->shift_by_register.temp2 = temp2->mapped_reg_num;
	mb->shift_by_register.temp3 = temp3->mapped_reg_num;
	mb->shift_by_register.size = size;
	mb->shift_by_register.type = type;

	comp_free_temp_register(tempc);
	comp_free_temp_register(temp1);
	comp_free_temp_register(temp2);
	comp_free_temp_register(temp3);
}

void comp_macroblock_impl_shift_by_register(union comp_compiler_mb_union* mb)
{
	comp_ppc_reg d = mb->shift_by_register.dest_reg;
	comp_ppc_reg tc = mb->shift_by_register.temp_count;
	comp_ppc_reg t1 = mb->shift_by_register.temp1;		//result
	comp_ppc_reg t2 = mb->shift_by_register.temp2;		//C flag (0/1)
	comp_ppc_reg t3 = mb->shift_by_register.temp3;		//V flag (0/1)
	int size = mb->shift_by_register.size;
	int type = mb->shift_by_register.type;
	int bits = size * 8;
	BOOL rox = (type == COMP_SHIFT_ROXL || type == COMP_SHIFT_ROXR);

	//Count modulo 64 (the destination register can also be the count register: not changed until the end)
	comp_ppc_andi(tc, mb->shift_by_register.count_reg, 63);

	if (rox)
	{
		//Rotation through X: k = count modulo (bits + 1), ROXR by k is ROXL by bits + 1 - k
		comp_ppc_li(t3, bits + 1);
		comp_ppc_divwuo(t2, tc, t3, FALSE);
		comp_ppc_mullw(t2, t2, t3, FALSE);
		comp_ppc_subf(t3, t2, tc, FALSE);
		if (type == COMP_SHIFT_ROXR)
		{
			comp_ppc_subfic(t3, t3, bits + 1);
			comp_ppc_cmplwi(PPCR_CR_TMP0, t3, bits + 1);
		} else {
			comp_ppc_cmplwi(PPCR_CR_TMP0, t3, 0);
		}
	}

	//Zero count (zero rotation for ROXL/ROXR): nothing is shifted
	comp_ppc_bc(PPC_B_CR_TMP0_EQ, 0);

	switch (type)
	{
	case COMP_SHIFT_ASL:
	case COMP_SHIFT_LSL:
		//Operand at the top of the register, the bits shifted out are lost at the top
		if (size == 1) comp_ppc_rlwinm(t1, d, 24, 0, 7, FALSE);
		else if (size == 2) comp_ppc_rlwinm(t1, d, 16, 0, 15, FALSE);
		else comp_ppc_mr(t1, d, FALSE);

		//C: the last bit shifted out (shifts of 32 and more give 0)
		comp_ppc_addi(t3, tc, -1);
		comp_ppc_slw(t2, t1, t3, FALSE);
		comp_ppc_rlwinm(t2, t2, 1, 31, 31, FALSE);

		if (type == COMP_SHIFT_ASL)
		{
			//V: the top count + 1 bits are not all the same, i.e. leading zeros of
			//(operand ^ sign) <= min(count, 31)
			comp_ppc_srawi(PPCR_SPECTMP_MAPPED, t1, 31, FALSE);
			comp_ppc_xor(PPCR_SPECTMP_MAPPED, t1, PPCR_SPECTMP_MAPPED, FALSE);
			comp_ppc_cntlzw(PPCR_SPECTMP_MAPPED, PPCR_SPECTMP_MAPPED, FALSE);
			comp_ppc_rlwinm(t3, tc, 27, 31, 31, FALSE);
			comp_ppc_neg(t3, t3, FALSE);
			comp_ppc_or(t3, t3, tc, FALSE);
			comp_ppc_andi(t3, t3, 31);
			comp_ppc_subf(t3, PPCR_SPECTMP_MAPPED, t3, FALSE);
			comp_ppc_rlwinm(t3, t3, 1, 31, 31, FALSE);
			comp_ppc_xori(t3, t3, 1);
		} else {
			comp_ppc_li(t3, 0);
		}

		//Shift, then back to the bottom of the register
		comp_ppc_slw(t1, t1, tc, FALSE);
		if (size == 1) comp_ppc_rlwinm(t1, t1, 8, 24, 31, FALSE);
		else if (size == 2) comp_ppc_rlwinm(t1, t1, 16, 16, 31, FALSE);
		break;

	case COMP_SHIFT_LSR:
		//Zero extended operand, C: the last bit shifted out
		if (size == 1) comp_ppc_rlwinm(t1, d, 0, 24, 31, FALSE);
		else if (size == 2) comp_ppc_rlwinm(t1, d, 0, 16, 31, FALSE);
		else comp_ppc_mr(t1, d, FALSE);
		comp_ppc_addi(t3, tc, -1);
		comp_ppc_srw(t2, t1, t3, FALSE);
		comp_ppc_andi(t2, t2, 1);
		comp_ppc_srw(t1, t1, tc, FALSE);
		comp_ppc_li(t3, 0);
		break;

	case COMP_SHIFT_ASR:
		//Sign extended operand, C: the last bit shifted out
		if (size == 1) comp_ppc_extsb(t1, d, FALSE);
		else if (size == 2) comp_ppc_extsh(t1, d, FALSE);
		else comp_ppc_mr(t1, d, FALSE);
		comp_ppc_addi(t3, tc, -1);
		comp_ppc_sraw(t2, t1, t3, FALSE);
		comp_ppc_andi(t2, t2, 1);
		comp_ppc_sraw(t1, t1, tc, FALSE);
		comp_ppc_li(t3, 0);
		break;

	case COMP_SHIFT_ROL:
	case COMP_SHIFT_ROR:
		//Repeat the byte/word in the whole register: a 32 bit rotation rotates each copy
		if (size == 1)
		{
			comp_ppc_rlwinm(t1, d, 0, 24, 31, FALSE);
			comp_ppc_rlwimi(t1, t1, 8, 16, 23, FALSE);
			comp_ppc_rlwimi(t1, t1, 16, 0, 15, FALSE);
		} else if (size == 2) {
			comp_ppc_rlwinm(t1, d, 0, 16, 31, FALSE);
			comp_ppc_rlwimi(t1, t1, 16, 0, 15, FALSE);
		} else {
			comp_ppc_mr(t1, d, FALSE);
		}

		if (type == COMP_SHIFT_ROL)
		{
			//C: the lowest bit of the result
			comp_ppc_rlwnm(t1, t1, tc, 0, 31, FALSE);
			comp_ppc_andi(t2, t1, 1);
		} else {
			//Rotate right = rotate left by -count, C: the highest bit of the result
			comp_ppc_neg(t3, tc, FALSE);
			comp_ppc_rlwnm(t1, t1, t3, 0, 31, FALSE);
			comp_ppc_rlwinm(t2, t1, (33 - bits) & 31, 31, 31, FALSE);
		}
		comp_ppc_li(t3, 0);
		break;

	case COMP_SHIFT_ROXL:
	case COMP_SHIFT_ROXR:
		//Rotate left by k (1..bits) through X:
		//result = (v << k) | (X << (k - 1)) | (v >> (bits + 1 - k)), new X = C = bit (bits - k) of v
		if (size == 1) comp_ppc_rlwinm(t1, d, 0, 24, 31, FALSE);
		else if (size == 2) comp_ppc_rlwinm(t1, d, 0, 16, 31, FALSE);
		else comp_ppc_mr(t1, d, FALSE);
		comp_ppc_rlwinm(t2, PPCR_FLAGS_MAPPED, 27, 31, 31, FALSE);

		comp_ppc_slw(tc, t1, t3, FALSE);
		comp_ppc_addi(PPCR_SPECTMP_MAPPED, t3, -1);
		comp_ppc_slw(PPCR_SPECTMP_MAPPED, t2, PPCR_SPECTMP_MAPPED, FALSE);
		comp_ppc_or(tc, tc, PPCR_SPECTMP_MAPPED, FALSE);
		comp_ppc_subfic(PPCR_SPECTMP_MAPPED, t3, bits + 1);
		comp_ppc_srw(PPCR_SPECTMP_MAPPED, t1, PPCR_SPECTMP_MAPPED, FALSE);
		comp_ppc_or(tc, tc, PPCR_SPECTMP_MAPPED, FALSE);
		comp_ppc_subfic(PPCR_SPECTMP_MAPPED, t3, bits);
		comp_ppc_srw(PPCR_SPECTMP_MAPPED, t1, PPCR_SPECTMP_MAPPED, FALSE);
		comp_ppc_andi(t2, PPCR_SPECTMP_MAPPED, 1);
		comp_ppc_mr(t1, tc, FALSE);
		comp_ppc_li(t3, 0);
		break;
	}

	//X = C for a non-zero count (not for ROL/ROR)
	if (type != COMP_SHIFT_ROL && type != COMP_SHIFT_ROR)
	{
		comp_ppc_rlwimi(PPCR_FLAGS_MAPPED, t2, 5, 26, 26, FALSE);
	}
	comp_ppc_b(0, 1);

	//Zero count: the operand is unchanged, C cleared (ROXL/ROXR: C = X), V cleared, X unchanged
	comp_ppc_branch_target(0);
	comp_ppc_mr(t1, d, FALSE);
	if (rox)
		comp_ppc_rlwinm(t2, PPCR_FLAGS_MAPPED, 27, 31, 31, FALSE);
	else
		comp_ppc_li(t2, 0);
	comp_ppc_li(t3, 0);

	comp_ppc_branch_target(1);

	//Insert the result into the destination, N and Z from the result
	if (size == 1)
	{
		comp_ppc_rlwimi(d, t1, 0, 24, 31, FALSE);
		comp_ppc_extsb(PPCR_SPECTMP_MAPPED, t1, TRUE);
	} else if (size == 2) {
		comp_ppc_rlwimi(d, t1, 0, 16, 31, FALSE);
		comp_ppc_extsh(PPCR_SPECTMP_MAPPED, t1, TRUE);
	} else {
		comp_ppc_mr(d, t1, FALSE);
		comp_ppc_mr(PPCR_SPECTMP_MAPPED, t1, TRUE);
	}
	helper_save_nz_flags_from_cr0();

	//C and V
	comp_ppc_rlwimi(PPCR_FLAGS_MAPPED, t2, 21, 10, 10, FALSE);
	comp_ppc_rlwimi(PPCR_FLAGS_MAPPED, t3, 22, 9, 9, FALSE);
}

/**
 * Summary of two decimal numbers stored in the lowest byte of the registers and the X flag (0 or 1).
 * The output is copied to the lowest byte of the destination register and C flag is returned
 * in the xflag_reg register (0 or 1).
 * Note: this macroblock uses the spec temp register.
 */
void comp_macroblock_push_add_decimal(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg, comp_ppc_reg xflag_reg)
{
	//TODO: it is not ideal that parts of the carry flag handling is folded into the macroblock: cannot be optimized away
	comp_tmp_reg* temp_reg = comp_allocate_temp_register(NULL, PPC_TMP_REG_NOTUSED_MAPPED);

	comp_mb_init(mb,
				comp_macroblock_impl_add_decimal,
				regsin,
				regsout);
	mb->three_regs_opcode.input_reg1 = input_reg;
	mb->three_regs_opcode.input_reg2 = xflag_reg;
	mb->three_regs_opcode.output_reg = output_reg;
	mb->three_regs_opcode.temp_reg = temp_reg->mapped_reg_num;

	comp_free_temp_register(temp_reg);
}

void comp_macroblock_impl_add_decimal(union comp_compiler_mb_union* mb)
{
	comp_ppc_reg input_reg = mb->three_regs_opcode.input_reg1;
	comp_ppc_reg xflag_reg = mb->three_regs_opcode.input_reg2;
	comp_ppc_reg output_reg = mb->three_regs_opcode.output_reg;
	comp_ppc_reg temp_reg = mb->three_regs_opcode.temp_reg;

	/* Same as the interpreter (WinUAE):
	 * lo = (src & 0xf) + (dst & 0xf) + X; newv = (src & 0xf0) + (dst & 0xf0) + lo;
	 * if (lo > 9) newv += 6; C = (newv & 0x3f0) > 0x90; if (C) newv += 0x60; */

	//temp = lo
	comp_ppc_andi(temp_reg, output_reg, 0xf);
	comp_ppc_andi(PPCR_SPECTMP_MAPPED, input_reg, 0xf);
	comp_ppc_add(temp_reg, temp_reg, PPCR_SPECTMP_MAPPED, FALSE);
	comp_ppc_add(temp_reg, temp_reg, xflag_reg, FALSE);

	//xflag = newv
	comp_ppc_andi(xflag_reg, output_reg, 0xf0);
	comp_ppc_andi(PPCR_SPECTMP_MAPPED, input_reg, 0xf0);
	comp_ppc_add(xflag_reg, xflag_reg, PPCR_SPECTMP_MAPPED, FALSE);
	comp_ppc_add(xflag_reg, xflag_reg, temp_reg, FALSE);

	//lo > 9: adjust the low digit
	comp_ppc_cmplwi(PPCR_CR_TMP0, temp_reg, 9);
	comp_ppc_bc(PPC_B_CR_TMP0_LE, 0);
	comp_ppc_addi(xflag_reg, xflag_reg, 6);
	comp_ppc_branch_target(0);

	//Carry: adjust the high digit, temp = C
	comp_ppc_andi(temp_reg, xflag_reg, 0x3f0);
	comp_ppc_cmplwi(PPCR_CR_TMP0, temp_reg, 0x90);
	comp_ppc_li(temp_reg, 0);
	comp_ppc_bc(PPC_B_CR_TMP0_LE, 0);
	comp_ppc_addi(xflag_reg, xflag_reg, 0x60);
	comp_ppc_li(temp_reg, 1);
	comp_ppc_branch_target(0);

	//Insert the result byte into the destination, return C
	comp_ppc_rlwimi(output_reg, xflag_reg, 0, 24, 31, FALSE);
	comp_ppc_mr(xflag_reg, temp_reg, FALSE);
}

/**
 * Subtraction of two decimal numbers stored in the lowest byte of the registers and the X flag (0 or 1).
 * The output is copied to the lowest byte of the destination register and C flag is returned
 * in the xflag_reg register (0 or 1).
 * Note: this macroblock uses the spec temp register.
 */
void comp_macroblock_push_sub_decimal(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg input_reg, comp_ppc_reg xflag_reg)
{
	//TODO: it is not ideal that parts of the carry flag handling is folded into the macroblock: cannot be optimized away
	comp_tmp_reg* temp_reg = comp_allocate_temp_register(NULL, PPC_TMP_REG_NOTUSED_MAPPED);

	comp_mb_init(mb,
				comp_macroblock_impl_sub_decimal,
				regsin,
				regsout);
	mb->three_regs_opcode.input_reg1 = input_reg;
	mb->three_regs_opcode.input_reg2 = xflag_reg;
	mb->three_regs_opcode.output_reg = output_reg;
	mb->three_regs_opcode.temp_reg = temp_reg->mapped_reg_num;

	comp_free_temp_register(temp_reg);
}

void comp_macroblock_impl_sub_decimal(union comp_compiler_mb_union* mb)
{
	comp_ppc_reg input_reg = mb->three_regs_opcode.input_reg1;
	comp_ppc_reg xflag_reg = mb->three_regs_opcode.input_reg2;
	comp_ppc_reg output_reg = mb->three_regs_opcode.output_reg;
	comp_ppc_reg temp_reg = mb->three_regs_opcode.temp_reg;

	/* Same as the interpreter (WinUAE), with w = (dst & 0xff) - (src & 0xff) - X:
	 * lo = (dst & 0xf) - (src & 0xf) - X; newv = w; bcd = 0;
	 * if (lo < 0) { newv -= 6; bcd = 6; } if (w < 0) newv -= 0x60;
	 * C = (w - bcd) < 0 */

	//temp = w
	comp_ppc_andi(temp_reg, output_reg, 0xff);
	comp_ppc_andi(PPCR_SPECTMP_MAPPED, input_reg, 0xff);
	comp_ppc_subf(temp_reg, PPCR_SPECTMP_MAPPED, temp_reg, FALSE);
	comp_ppc_subf(temp_reg, xflag_reg, temp_reg, FALSE);

	//xflag = lo
	comp_ppc_andi(PPCR_SPECTMP_MAPPED, input_reg, 0xf);
	comp_ppc_add(xflag_reg, xflag_reg, PPCR_SPECTMP_MAPPED, FALSE);
	comp_ppc_andi(PPCR_SPECTMP_MAPPED, output_reg, 0xf);
	comp_ppc_subf(xflag_reg, xflag_reg, PPCR_SPECTMP_MAPPED, FALSE);

	//spec temp = w
	comp_ppc_mr(PPCR_SPECTMP_MAPPED, temp_reg, FALSE);

	//lo < 0: adjust the low digit
	comp_ppc_mr(xflag_reg, xflag_reg, TRUE);
	comp_ppc_li(xflag_reg, 0);
	comp_ppc_bc(PPC_B_CR_TMP0_GE, 0);
	comp_ppc_addi(temp_reg, temp_reg, -6);
	comp_ppc_branch_target(0);

	//C = (w - bcd) < 0
	comp_ppc_mr(temp_reg, temp_reg, TRUE);
	comp_ppc_bc(PPC_B_CR_TMP0_GE, 0);
	comp_ppc_li(xflag_reg, 1);
	comp_ppc_branch_target(0);

	//w < 0: adjust the high digit
	comp_ppc_mr(PPCR_SPECTMP_MAPPED, PPCR_SPECTMP_MAPPED, TRUE);
	comp_ppc_bc(PPC_B_CR_TMP0_GE, 0);
	comp_ppc_addi(temp_reg, temp_reg, -0x60);
	comp_ppc_branch_target(0);

	//Insert the result byte into the destination (C is in xflag)
	comp_ppc_rlwimi(output_reg, temp_reg, 0, 24, 31, FALSE);
}

/**
 * Subtraction of a decimal number stored in the lowest byte of the registers and the X flag (0 or 1) from zero.
 * The output is copied to the lowest byte of the destination register and C flag is returned
 * in the xflag_reg register (0 or 1).
 * Note: this macroblock uses the spec temp register.
 */
void comp_macroblock_push_negate_decimal(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg output_reg, comp_ppc_reg xflag_reg)
{
	//TODO: it is not ideal that parts of the carry flag handling is folded into the macroblock: cannot be optimized away
	comp_tmp_reg* temp_reg = comp_allocate_temp_register(NULL, PPC_TMP_REG_NOTUSED_MAPPED);

	comp_mb_init(mb,
				comp_macroblock_impl_negate_decimal,
				regsin,
				regsout);
	mb->three_regs_opcode.input_reg2 = xflag_reg;
	mb->three_regs_opcode.output_reg = output_reg;
	mb->three_regs_opcode.temp_reg = temp_reg->mapped_reg_num;

	comp_free_temp_register(temp_reg);
}

void comp_macroblock_impl_negate_decimal(union comp_compiler_mb_union* mb)
{
	comp_ppc_reg xflag_reg = mb->three_regs_opcode.input_reg2;
	comp_ppc_reg output_reg = mb->three_regs_opcode.output_reg;
	comp_ppc_reg temp_reg = mb->three_regs_opcode.temp_reg;

	/* Same as the interpreter (WinUAE):
	 * lo = -(dst & 0xf) - X; if (lo != 0) lo -= 6; newv = -(dst & 0xf0) + lo;
	 * C = (newv & 0x1f0) > 0x90; if (C) newv -= 0x60; */

	//temp = lo
	comp_ppc_andi(temp_reg, output_reg, 0xf);
	comp_ppc_add(temp_reg, temp_reg, xflag_reg, FALSE);
	comp_ppc_neg(temp_reg, temp_reg, TRUE);

	//lo != 0: adjust the low digit
	comp_ppc_bc(PPC_B_CR_TMP0_EQ, 0);
	comp_ppc_addi(temp_reg, temp_reg, -6);
	comp_ppc_branch_target(0);

	//xflag = newv
	comp_ppc_andi(xflag_reg, output_reg, 0xf0);
	comp_ppc_subf(xflag_reg, xflag_reg, temp_reg, FALSE);

	//Carry: adjust the high digit, temp = C
	comp_ppc_andi(temp_reg, xflag_reg, 0x1f0);
	comp_ppc_cmplwi(PPCR_CR_TMP0, temp_reg, 0x90);
	comp_ppc_li(temp_reg, 0);
	comp_ppc_bc(PPC_B_CR_TMP0_LE, 0);
	comp_ppc_addi(xflag_reg, xflag_reg, -0x60);
	comp_ppc_li(temp_reg, 1);
	comp_ppc_branch_target(0);

	//Insert the result byte into the destination, return C
	comp_ppc_rlwimi(output_reg, xflag_reg, 0, 24, 31, FALSE);
	comp_ppc_mr(xflag_reg, temp_reg, FALSE);
}

/** ------------------------------------------------------------------------------
 * FPU data instructions
 *
 * FMOVE/FADD/FSUB/FMUL/FDIV/FABS/FNEG/FCMP/FTST (and the FD... forms) from an
 * FP register, Dn, memory or immediate, and FMOVE.L/S/D FPn,<ea> are compiled
 * to PowerPC floating point code. The FPU emulation (fpp.c) is very exact:
 * condition codes, exception and accrued bits, FPIAR, the FPCR rounding mode
 * and precision, the original bits of FMOVEM loaded extended values. So the
 * compiled code only handles the case where all of that is trivial, and
 * checks for it at run time:
 *  - FPCR has extended precision and no exceptions enabled; any rounding
 *    mode: the host FPU rounds in the same mode around the rounding
 *    operations, like the interpreter does with fesetround(),
 *  - every operand and the result is zero or a normal number below 2^1023
 *    (no denormal, infinity, NaN, nor the largest numbers; no division by
 *    zero, FCMP of two zeros goes to the interpreter too),
 *  - FMOVE to memory: the value fits the target format without any exception.
 * Then the result is the same IEEE double operation the interpreter does, the
 * condition codes are N and Z, no exception bit is set (the interpreter's
 * softfloat check finds nothing for zeros either). Everything else runs the
 * instruction through the interpreter (the slow path), before anything was
 * changed: the source operand is read again there.
 *
 * The 68k registers are written back to the Regs structure before (all
 * mappings are flushed), the code works with raw PowerPC registers:
 * r4 FPCR, r5 68k address, r6 host address, r7 mapping temp, r8-r12 temps, f0-f3.
 * No FPR is kept live across a memory handler call (the stub does not save
 * FPRs): memory is read before and written after the floating point work.
 * ------------------------------------------------------------------------------
 */

extern uae_u8 fp_exten_valid;
extern uae_u8* current_compile_p;
extern int jit_fpu_enabled;

//2^52 + 2^31: converts a signed 32 bit integer to double without fcfid (not on G3/G4)
static const double jit_fpu_int_magic __attribute__((aligned(8))) = 4503601774854144.0;
//2^52: x + 2^52 - 2^52 rounds 0 <= x < 2^52 to an integer
static const double jit_fpu_2p52 __attribute__((aligned(8))) = 4503599627370496.0;
//FMOVE to an integer: no exception below these (fpp_move_out_exceptions): B, W, L
static const double jit_fpu_int_limit[3] __attribute__((aligned(8))) = { 127.0, 32767.0, 2147483647.0 };

#define FPU_R(n)		PPCR_MAPPED_REG(n)
#define FPU_OFF_FP(n)	((uae_u16)(COMP_GET_OFFSET_IN_REGS(fp[0]) + (n) * 8))
#define FPU_OFF_TMP		((uae_u16)COMP_GET_OFFSET_IN_REGS(jit_fp_tmp[0]))
#define FPU_OFF_STAGE(n)	((uae_u16)(COMP_GET_OFFSET_IN_REGS(jit_fp_stage[0]) + (n) * 4))
#define FPU_OFF_REG(n)	((uae_u16)((n) * 4))	//D0-D7: 0-7, A0-A7: 8-15

//bc BO/BI pairs (BO << 5 | BI)
#define FPU_BC_CR0_NE	0x0082
#define FPU_BC_CR0_EQ	0x0182
#define FPU_BC_CR0_GT	0x0181

//Forward branches to the slow path, patched when the slow path is emitted
#define FPU_MAX_SLOW 40
static uae_u32* fpu_slow_branch[FPU_MAX_SLOW];
static int fpu_slow_count;

STATIC_INLINE void fpu_bc_slow(int bibo)
{
	if (fpu_slow_count >= FPU_MAX_SLOW)
	{
		write_log("JIT error: too many FPU slow path branches\n");
		abort();
	}
	fpu_slow_branch[fpu_slow_count++] = (uae_u32*) current_compile_p;
	comp_ppc_emit_word(0x40000000 | (bibo << 16));
}

STATIC_INLINE uae_u32* fpu_bc_fwd(int bibo)
{
	uae_u32* at = (uae_u32*) current_compile_p;
	comp_ppc_emit_word(0x40000000 | (bibo << 16));
	return at;
}

STATIC_INLINE uae_u32* fpu_b_fwd(void)
{
	uae_u32* at = (uae_u32*) current_compile_p;
	comp_ppc_emit_word(0x48000000);
	return at;
}

//Points a forward branch emitted by fpu_bc_fwd/fpu_b_fwd/fpu_bc_slow to the current position
STATIC_INLINE void fpu_patch(uae_u32* at)
{
	uae_u32 offset = (uae_u32) current_compile_p - (uae_u32) at;

	if ((*at >> 26) == 18)
		*at |= offset & 0x03fffffc;
	else
		*at |= offset & 0x0000fffc;
}

/* Slow path unless the double with the high word in hireg is a normal number
 * below 2^1023 (exponent 1..0x7fd) */
STATIC_INLINE void fpu_check_double(comp_ppc_reg hireg, comp_ppc_reg tmp)
{
	comp_ppc_rlwinm(tmp, hireg, 12, 21, 31, FALSE);
	comp_ppc_addi(tmp, tmp, (uae_u16) -1);
	comp_ppc_cmplwi(0, tmp, 0x7fc);
	fpu_bc_slow(FPU_BC_CR0_GT);
}

/* Slow path unless the double (hireg, loreg) is zero or a normal number below 2^1023 */
STATIC_INLINE void fpu_check_double_z(comp_ppc_reg hireg, comp_ppc_reg loreg, comp_ppc_reg tmp)
{
	uae_u32* ok;

	comp_ppc_rlwinm(tmp, hireg, 12, 21, 31, FALSE);
	comp_ppc_addi(tmp, tmp, (uae_u16) -1);
	comp_ppc_cmplwi(0, tmp, 0x7fc);
	ok = fpu_bc_fwd(PPC_B_CR_TMP0_LE);
	//Not normal: only +0/-0 stay on the fast path
	comp_ppc_rlwinm(tmp, hireg, 0, 1, 31, FALSE);
	comp_ppc_or(tmp, tmp, loreg, TRUE);
	fpu_bc_slow(FPU_BC_CR0_NE);
	fpu_patch(ok);
}

/* Slow path unless the single in reg is zero or a normal number */
STATIC_INLINE void fpu_check_single_z(comp_ppc_reg reg, comp_ppc_reg tmp)
{
	uae_u32* ok;

	comp_ppc_rlwinm(tmp, reg, 9, 24, 31, FALSE);
	comp_ppc_addi(tmp, tmp, (uae_u16) -1);
	comp_ppc_cmplwi(0, tmp, 253);
	ok = fpu_bc_fwd(PPC_B_CR_TMP0_LE);
	comp_ppc_rlwinm(tmp, reg, 0, 1, 31, TRUE);
	fpu_bc_slow(FPU_BC_CR0_NE);
	fpu_patch(ok);
}

/* r9 |= Z (0x04000000) if the checked double with this high word is zero
 * (after fpu_check_double_z the exponent tells it) */
STATIC_INLINE void fpu_emit_z_from_double(comp_ppc_reg hireg, comp_ppc_reg tmp)
{
	uae_u32* skip;

	comp_ppc_rlwinm(tmp, hireg, 0, 1, 11, TRUE);
	skip = fpu_bc_fwd(FPU_BC_CR0_NE);
	comp_ppc_oris(FPU_R(9), FPU_R(9), 0x0400);
	fpu_patch(skip);
}

/* Slow path unless the single in reg is a normal number (exponent 1..254) */
STATIC_INLINE void fpu_check_single(comp_ppc_reg reg, comp_ppc_reg tmp)
{
	comp_ppc_rlwinm(tmp, reg, 9, 24, 31, FALSE);
	comp_ppc_addi(tmp, tmp, (uae_u16) -1);
	comp_ppc_cmplwi(0, tmp, 253);
	fpu_bc_slow(FPU_BC_CR0_GT);
}

/* Switches the host FPU to the FPCR rounding mode (FPCR in r4), if it is not
 * round to nearest. 68k modes RN, RZ, RM, RP = 0, 1, 2, 3, PowerPC RN, RZ, RP, RM
 * = 0, 1, 2, 3: swap the last two. The FPSCR field 7 (XE, NI, RN) is set, XE and
 * NI are 0 as everywhere in MorphUAE. Must be undone with fpu_restore_rounding()
 * before anything else runs (slow path, memory handlers). */
STATIC_INLINE void fpu_set_rounding(void)
{
	uae_u32* skip;

	comp_ppc_andi(FPU_R(11), FPU_R(4), 0x0030);
	skip = fpu_bc_fwd(FPU_BC_CR0_EQ);
	comp_ppc_rlwinm(FPU_R(11), FPU_R(4), 28, 30, 31, FALSE);	//68k mode
	comp_ppc_rlwinm(FPU_R(12), FPU_R(11), 31, 31, 31, FALSE);	//mode >> 1
	comp_ppc_xor(FPU_R(11), FPU_R(11), FPU_R(12), FALSE);		//PowerPC mode
	comp_ppc_stw(FPU_R(11), FPU_OFF_TMP + 4, PPCR_REGS_BASE_MAPPED);
	comp_ppc_lfd(0, FPU_OFF_TMP, PPCR_REGS_BASE_MAPPED);
	comp_ppc_mtfsf(0x01, 0);
	fpu_patch(skip);
}

STATIC_INLINE void fpu_restore_rounding(void)
{
	uae_u32* skip;

	comp_ppc_andi(FPU_R(11), FPU_R(4), 0x0030);
	skip = fpu_bc_fwd(FPU_BC_CR0_EQ);
	comp_ppc_mtfsfi(7, 0);
	fpu_patch(skip);
}

//r5 = the 68k address of a memory operand (before a predecrement is stored)
//reg += value (r11 temp for values beyond 16 bits)
STATIC_INLINE void fpu_emit_add_const(comp_ppc_reg reg, uae_s32 value)
{
	if (value == 0)
		return;
	if (value >= -32768 && value <= 32767)
	{
		comp_ppc_addi(reg, reg, (uae_u16) value);
	}
	else
	{
		comp_ppc_liw(FPU_R(11), (uae_u32) value);
		comp_ppc_add(reg, reg, FPU_R(11), FALSE);
	}
}

STATIC_INLINE void fpu_emit_address(const struct comp_fpu_insn* d)
{
	switch (d->eamode)
	{
	case COMP_FPU_EA_IND:
	case COMP_FPU_EA_POSTINC:
		comp_ppc_lwz(FPU_R(5), FPU_OFF_REG(8 + d->eareg), PPCR_REGS_BASE_MAPPED);
		break;
	case COMP_FPU_EA_PREDEC:
		comp_ppc_lwz(FPU_R(5), FPU_OFF_REG(8 + d->eareg), PPCR_REGS_BASE_MAPPED);
		comp_ppc_addi(FPU_R(5), FPU_R(5), (uae_u16) -d->incr);
		break;
	case COMP_FPU_EA_DISP:
		comp_ppc_lwz(FPU_R(5), FPU_OFF_REG(8 + d->eareg), PPCR_REGS_BASE_MAPPED);
		comp_ppc_addi(FPU_R(5), FPU_R(5), (uae_u16) d->disp);
		break;
	case COMP_FPU_EA_ABS:
		comp_ppc_liw(FPU_R(5), (uae_u32) d->disp);
		break;
	case COMP_FPU_EA_INDEX:
		//Like get_disp_ea_020(): base (An, PC or none) + displacement, the index
		//(word sign extended) << scale unless suppressed, and with memory
		//indirection: preindexed [base + disp + index] + od,
		//postindexed [base + disp] + index + od. r9 = index, r11 temp.
		if (d->pcrel)
		{
			comp_ppc_liw(FPU_R(5), (uae_u32) d->disp);
		}
		else
		{
			comp_ppc_lwz(FPU_R(5), FPU_OFF_REG(8 + d->eareg), PPCR_REGS_BASE_MAPPED);
			fpu_emit_add_const(FPU_R(5), d->disp);
		}
		if (!d->idxsup)
		{
			comp_ppc_lwz(FPU_R(9), FPU_OFF_REG(d->idxreg), PPCR_REGS_BASE_MAPPED);
			if (d->idxword)
				comp_ppc_extsh(FPU_R(9), FPU_R(9), FALSE);
			if (d->scale)
				comp_ppc_rlwinm(FPU_R(9), FPU_R(9), d->scale, 0, 31 - d->scale, FALSE);
			if (d->memind != 2)
				comp_ppc_add(FPU_R(5), FPU_R(5), FPU_R(9), FALSE);
		}
		if (d->memind)
		{
			//The pointer (the memory stub keeps r3-r12)
			if (d->spec_ind)
			{
				comp_ppc_stw(FPU_R(5), (uae_u16) COMP_GET_OFFSET_IN_REGS(jit_mem_addr), PPCR_REGS_BASE_MAPPED);
				helper_call_jit_mem_slow_stub(JIT_MEM_SLOW_PARAM(0, 1, 4, 0, 0));
				comp_ppc_lwz(FPU_R(5), (uae_u16)(COMP_GET_OFFSET_IN_REGS(jit_mem_bounce_rd) + JIT_MEM_BOUNCE_MID),
						PPCR_REGS_BASE_MAPPED);
			}
			else
			{
				helper_emit_checked_map(FPU_R(5), FPU_R(6), FPU_R(7), JIT_MAP_READ, 1, 4);
				comp_ppc_lwz(FPU_R(5), 0, FPU_R(6));
			}
			if (d->memind == 2 && !d->idxsup)
				comp_ppc_add(FPU_R(5), FPU_R(5), FPU_R(9), FALSE);
			fpu_emit_add_const(FPU_R(5), d->od);
		}
		break;
	}
}

STATIC_INLINE int fpu_is_memory(const struct comp_fpu_insn* d)
{
	return (d->eamode >= COMP_FPU_EA_IND && d->eamode <= COMP_FPU_EA_ABS) || d->eamode == COMP_FPU_EA_INDEX;
}

//Stores the changed address register for (An)+ and -(An), r5 is the address
STATIC_INLINE void fpu_emit_areg_update(const struct comp_fpu_insn* d)
{
	if (d->eamode == COMP_FPU_EA_POSTINC)
	{
		comp_ppc_addi(FPU_R(9), FPU_R(5), d->incr);
		comp_ppc_stw(FPU_R(9), FPU_OFF_REG(8 + d->eareg), PPCR_REGS_BASE_MAPPED);
	}
	else if (d->eamode == COMP_FPU_EA_PREDEC)
	{
		comp_ppc_stw(FPU_R(5), FPU_OFF_REG(8 + d->eareg), PPCR_REGS_BASE_MAPPED);
	}
}

//FPIAR: the 68040 sets it for every data instruction (with FPCR 0 the 68881/68882 does not)
STATIC_INLINE void fpu_emit_fpiar(const struct comp_fpu_insn* d)
{
	if (currprefs.cpu_level >= 4)
	{
		comp_ppc_liw(FPU_R(12), d->pc);
		comp_ppc_stw(FPU_R(12), (uae_u16) COMP_GET_OFFSET_IN_REGS(fpiar), PPCR_REGS_BASE_MAPPED);
	}
}

/* Extended (r8 = sign/exponent, r10 = mantissa high, r12 = mantissa low) to
 * double (r8 high, r10 low word), temps r9, r11. Only what to_exten() converts
 * exactly and fmovem_load_exten() does not keep the 80 bits of: zero with
 * exponent 0, or a normal number (integer bit set) with the exponent of a
 * normal double and the low 11 mantissa bits 0. Anything else: slow path. */
STATIC_INLINE void fpu_emit_ext_to_double(void)
{
	uae_u32* nonzero;
	uae_u32* done;

	comp_ppc_or(FPU_R(11), FPU_R(10), FPU_R(12), TRUE);
	nonzero = fpu_bc_fwd(FPU_BC_CR0_NE);
	//Zero mantissa: only a true zero (exponent 0) is exact
	comp_ppc_rlwinm(FPU_R(11), FPU_R(8), 0, 1, 15, TRUE);
	fpu_bc_slow(FPU_BC_CR0_NE);
	comp_ppc_rlwinm(FPU_R(8), FPU_R(8), 0, 0, 0, FALSE);
	comp_ppc_li(FPU_R(10), 0);
	done = fpu_b_fwd();

	fpu_patch(nonzero);
	comp_ppc_andis(FPU_R(11), FPU_R(10), 0x8000);			//integer bit
	fpu_bc_slow(FPU_BC_CR0_EQ);
	comp_ppc_andi(FPU_R(11), FPU_R(12), 0x07ff);			//bits a double cannot hold
	fpu_bc_slow(FPU_BC_CR0_NE);
	comp_ppc_rlwinm(FPU_R(11), FPU_R(8), 16, 17, 31, FALSE);	//exponent
	comp_ppc_addi(FPU_R(11), FPU_R(11), (uae_u16) -(16383 - 1023 + 1));
	comp_ppc_cmplwi(0, FPU_R(11), 0x7fd);
	fpu_bc_slow(FPU_BC_CR0_GT);
	comp_ppc_addi(FPU_R(11), FPU_R(11), 1);				//double exponent 1..0x7fe
	comp_ppc_rlwinm(FPU_R(9), FPU_R(10), 21, 12, 31, FALSE);
	comp_ppc_rlwimi(FPU_R(9), FPU_R(11), 20, 1, 11, FALSE);
	comp_ppc_rlwimi(FPU_R(9), FPU_R(8), 0, 0, 0, FALSE);
	comp_ppc_rlwinm(FPU_R(11), FPU_R(12), 21, 11, 31, FALSE);
	comp_ppc_rlwimi(FPU_R(11), FPU_R(10), 21, 0, 10, FALSE);
	comp_ppc_mr(FPU_R(8), FPU_R(9), FALSE);
	comp_ppc_mr(FPU_R(10), FPU_R(11), FALSE);
	fpu_patch(done);
}

/* Double (r8 high, r10 low word) to extended (r8, r10, r12) like from_exten(),
 * temps r9, r11. Zeros and normal numbers, slow path for the rest. */
STATIC_INLINE void fpu_emit_double_to_ext(void)
{
	uae_u32* zero;
	uae_u32* done;

	comp_ppc_rlwinm(FPU_R(11), FPU_R(8), 12, 21, 31, TRUE);	//exponent
	zero = fpu_bc_fwd(FPU_BC_CR0_EQ);
	comp_ppc_cmplwi(0, FPU_R(11), 0x7ff);
	fpu_bc_slow(FPU_BC_CR0_EQ);
	comp_ppc_addi(FPU_R(11), FPU_R(11), 16383 - 1023);
	comp_ppc_rlwinm(FPU_R(9), FPU_R(11), 16, 1, 15, FALSE);
	comp_ppc_rlwimi(FPU_R(9), FPU_R(8), 0, 0, 0, FALSE);		//sign
	comp_ppc_rlwinm(FPU_R(12), FPU_R(10), 11, 0, 20, FALSE);	//mantissa low
	comp_ppc_rlwinm(FPU_R(11), FPU_R(8), 11, 1, 20, FALSE);	//mantissa high
	comp_ppc_rlwimi(FPU_R(11), FPU_R(10), 11, 21, 31, FALSE);
	comp_ppc_oris(FPU_R(11), FPU_R(11), 0x8000);
	comp_ppc_mr(FPU_R(8), FPU_R(9), FALSE);
	comp_ppc_mr(FPU_R(10), FPU_R(11), FALSE);
	done = fpu_b_fwd();

	fpu_patch(zero);
	//Exponent 0: only zeros, denormals to the slow path
	comp_ppc_rlwinm(FPU_R(9), FPU_R(8), 0, 1, 31, FALSE);
	comp_ppc_or(FPU_R(9), FPU_R(9), FPU_R(10), TRUE);
	fpu_bc_slow(FPU_BC_CR0_NE);
	comp_ppc_rlwinm(FPU_R(8), FPU_R(8), 0, 0, 0, FALSE);
	comp_ppc_li(FPU_R(10), 0);
	comp_ppc_li(FPU_R(12), 0);
	fpu_patch(done);
}

//Loads the raw operand: r8 (high word / integer / single), r10 (low word of a double),
//extended: r8, r10, r12
STATIC_INLINE void fpu_emit_load_raw(const struct comp_fpu_insn* d)
{
	switch (d->eamode)
	{
	case COMP_FPU_EA_DREG:
		comp_ppc_lwz(FPU_R(8), FPU_OFF_REG(d->eareg), PPCR_REGS_BASE_MAPPED);
		break;
	case COMP_FPU_EA_IMM:
		comp_ppc_liw(FPU_R(8), d->imm[0]);
		if (d->fmt == COMP_FPU_FMT_D || d->fmt == COMP_FPU_FMT_X)
			comp_ppc_liw(FPU_R(10), d->imm[1]);
		if (d->fmt == COMP_FPU_FMT_X)
			comp_ppc_liw(FPU_R(12), d->imm[2]);
		break;
	default:
		fpu_emit_address(d);
		{
			int count = d->fmt == COMP_FPU_FMT_D ? 2 : d->fmt == COMP_FPU_FMT_X ? 3 : 1;
			int size = count > 1 ? 4 : d->bytes;
			if (d->spec_mem)
			{
				comp_ppc_stw(FPU_R(5), (uae_u16) COMP_GET_OFFSET_IN_REGS(jit_mem_addr), PPCR_REGS_BASE_MAPPED);
				helper_call_jit_mem_slow_stub(JIT_MEM_SLOW_PARAM(0, count, size, 0, 0));
				comp_ppc_addi(FPU_R(6), PPCR_REGS_BASE_MAPPED,
						(uae_u16)(COMP_GET_OFFSET_IN_REGS(jit_mem_bounce_rd) + JIT_MEM_BOUNCE_MID));
			}
			else
			{
				helper_emit_checked_map(FPU_R(5), FPU_R(6), FPU_R(7), JIT_MAP_READ, count, size);
			}
		}
		switch (d->fmt)
		{
		case COMP_FPU_FMT_X:
			comp_ppc_lwz(FPU_R(12), 8, FPU_R(6));
			/* fall through */
		case COMP_FPU_FMT_D:
			comp_ppc_lwz(FPU_R(8), 0, FPU_R(6));
			comp_ppc_lwz(FPU_R(10), 4, FPU_R(6));
			break;
		case COMP_FPU_FMT_W:
			comp_ppc_lhz(FPU_R(8), 0, FPU_R(6));
			break;
		case COMP_FPU_FMT_B:
			comp_ppc_lbz(FPU_R(8), 0, FPU_R(6));
			break;
		default:
			comp_ppc_lwz(FPU_R(8), 0, FPU_R(6));
			break;
		}
		break;
	}
}

//Loads the source operand of opclass 2 into f1 (slow path for the special values,
//zero too if nonzero is set: the divisor)
STATIC_INLINE void fpu_emit_load_source(const struct comp_fpu_insn* d, int nonzero)
{
	fpu_emit_load_raw(d);

	//Convert to double in f1
	switch (d->fmt)
	{
	case COMP_FPU_FMT_X:
		fpu_emit_ext_to_double();
		/* fall through */
	case COMP_FPU_FMT_D:
		if (nonzero)
			fpu_check_double(FPU_R(8), FPU_R(9));
		else
			fpu_check_double_z(FPU_R(8), FPU_R(10), FPU_R(9));
		comp_ppc_stw(FPU_R(8), FPU_OFF_TMP, PPCR_REGS_BASE_MAPPED);
		comp_ppc_stw(FPU_R(10), FPU_OFF_TMP + 4, PPCR_REGS_BASE_MAPPED);
		comp_ppc_lfd(1, FPU_OFF_TMP, PPCR_REGS_BASE_MAPPED);
		break;
	case COMP_FPU_FMT_S:
		if (nonzero)
			fpu_check_single(FPU_R(8), FPU_R(9));
		else
			fpu_check_single_z(FPU_R(8), FPU_R(9));
		comp_ppc_stw(FPU_R(8), FPU_OFF_TMP, PPCR_REGS_BASE_MAPPED);
		comp_ppc_lfs(1, FPU_OFF_TMP, PPCR_REGS_BASE_MAPPED);
		break;
	default:
		//Integer: sign extend, convert through 2^52 + 2^31 (0 gives +0)
		if (d->fmt == COMP_FPU_FMT_W)
			comp_ppc_extsh(FPU_R(8), FPU_R(8), FALSE);
		else if (d->fmt == COMP_FPU_FMT_B)
			comp_ppc_extsb(FPU_R(8), FPU_R(8), FALSE);
		if (nonzero)
		{
			comp_ppc_cmplwi(0, FPU_R(8), 0);
			fpu_bc_slow(FPU_BC_CR0_EQ);
		}
		comp_ppc_xoris(FPU_R(9), FPU_R(8), 0x8000);
		comp_ppc_lis(FPU_R(11), 0x4330);
		comp_ppc_stw(FPU_R(11), FPU_OFF_TMP, PPCR_REGS_BASE_MAPPED);
		comp_ppc_stw(FPU_R(9), FPU_OFF_TMP + 4, PPCR_REGS_BASE_MAPPED);
		comp_ppc_lfd(1, FPU_OFF_TMP, PPCR_REGS_BASE_MAPPED);
		comp_ppc_liw(FPU_R(11), (uae_u32) &jit_fpu_int_magic);
		comp_ppc_lfd(0, 0, FPU_R(11));
		comp_ppc_fsub(1, 1, 0);
		break;
	}
}

STATIC_INLINE int fpu_op_monadic(int op)
{
	switch (op)
	{
	case 0x00: case 0x40: case 0x44:
	case 0x01: case 0x03:
	case 0x04: case 0x41: case 0x45:
	case 0x18: case 0x58: case 0x5c:
	case 0x1a: case 0x5a: case 0x5e:
		return TRUE;
	}
	return FALSE;
}

STATIC_INLINE int fpu_op_dyadic(int op)
{
	return (op & 0x30) == 0x20;
}

//The operations compiled for opclass 0 and 2
STATIC_INLINE int fpu_op_supported(int op)
{
	switch (op)
	{
	case 0x00: case 0x40: case 0x44:	//FMOVE, FSMOVE, FDMOVE
	case 0x01:							//FINT
	case 0x03:							//FINTRZ
	case 0x04: case 0x41: case 0x45:	//FSQRT, FSSQRT, FDSQRT
	case 0x18: case 0x58: case 0x5c:	//FABS, FSABS, FDABS
	case 0x1a: case 0x5a: case 0x5e:	//FNEG, FSNEG, FDNEG
	case 0x20: case 0x60: case 0x64:	//FDIV, FSDIV, FDDIV
	case 0x22: case 0x62: case 0x66:	//FADD, FSADD, FDADD
	case 0x23: case 0x63: case 0x67:	//FMUL, FSMUL, FDMUL
	case 0x28: case 0x68: case 0x6c:	//FSUB, FSSUB, FDSUB
	case 0x38:				//FCMP
	case 0x3a:				//FTST
		return TRUE;
	}
	return FALSE;
}

/* d8(An,Xn) / d8(PC,Xn), brief or full extension format (68020+), like
 * get_disp_ea_020(). pcrel: PC relative (base = address of the extension
 * word). Returns the length of the extension words. */
static int fpu_decode_index(struct comp_fpu_insn* d, uae_u16* ext, int pcrel)
{
	uae_u16 w = do_get_mem_word(ext);
	uae_u16* p = ext + 1;
	uae_u32 base = pcrel ? d->pc + 4 : 0;

	d->eamode = COMP_FPU_EA_INDEX;
	d->idxreg = (w >> 12) & 15;
	d->idxword = (w & 0x800) == 0;
	d->scale = (w >> 9) & 3;

	if (!(w & 0x100))
	{
		d->pcrel = pcrel;
		d->disp = base + (uae_s8)(w & 0xff);
		return 2;
	}

	//Full format: base suppress, index suppress, base and outer displacement
	if (w & 0x80)
	{
		d->pcrel = TRUE;	//no base register
		base = 0;
	}
	else
	{
		d->pcrel = pcrel;
	}
	d->idxsup = (w & 0x40) != 0;
	d->disp = base;
	switch ((w >> 4) & 3)
	{
	case 2:
		d->disp += (uae_s16) do_get_mem_word(p);
		p++;
		break;
	case 3:
		d->disp += (do_get_mem_word(p) << 16) | do_get_mem_word(p + 1);
		p += 2;
		break;
	}
	switch (w & 3)
	{
	case 2:
		d->od = (uae_s16) do_get_mem_word(p);
		p++;
		break;
	case 3:
		d->od = (do_get_mem_word(p) << 16) | do_get_mem_word(p + 1);
		p += 2;
		break;
	}
	if (w & 3)
		d->memind = (w & 4) ? 2 : 1;
	return (p - ext) * 2;
}

/**
 * Decodes an FPU data instruction. Returns FALSE if it is not compiled
 * (it is then executed by the interpreter, as before).
 */
int comp_fpu_decode(const cpu_history* h, struct comp_fpu_insn* d)
{
	static const uae_u8 fmt_bytes[8] = { 4, 4, 12, 0, 2, 8, 1, 0 };
	uae_u16* loc = h->location;
	uae_u16* ext = loc + 2;
	uae_u16 opcode = do_get_mem_word(loc);
	uae_u16 extra = do_get_mem_word(loc + 1);
	int mode = (opcode >> 3) & 7;
	int reg = opcode & 7;
	int len = 4;

	//FPU present (68020/68030 + 68881/68882 or 68040), not the 68060 (its FPU can be disabled in PCR)
	if (!jit_fpu_enabled || (currprefs.cpu_level != 3 && currprefs.cpu_level != 4))
		return FALSE;
	if ((opcode & 0xffc0) != 0xf200)
		return FALSE;

	memset(d, 0, sizeof(*d));
	d->opcode = opcode;
	d->extra = extra;
	d->pc = h->pc;
	d->location = (uae_u32) loc;
	d->opclass = extra >> 13;
	d->op = extra & 0x7f;
	d->fpreg = (extra >> 7) & 7;

	switch (d->opclass)
	{
	case 0:
		if ((opcode & 0x3f) != 0 || !fpu_op_supported(d->op))
			return FALSE;
		d->eamode = COMP_FPU_EA_FPREG;
		d->srcfp = (extra >> 10) & 7;
		break;
	case 2:
	case 3:
	case 4:
	case 5:
	case 6:
	case 7:
		if (d->opclass >= 6)
		{
			//FMOVEM.X with a static register list
			if ((extra & 0x0800) || (extra & 0xff) == 0)
				return FALSE;
			d->fmt = COMP_FPU_FMT_X;
		}
		else if (d->opclass >= 4)
		{
			//FMOVE(M).L <ea>,FPCR/FPSR/FPIAR and back: at least one register
			//(none means FPIAR on the 68881, left to the interpreter)
			d->ctrlmask = (extra >> 10) & 7;
			if ((extra & 0x03ff) || d->ctrlmask == 0)
				return FALSE;
			d->nregs = (d->ctrlmask & 1) + ((d->ctrlmask >> 1) & 1) + ((d->ctrlmask >> 2) & 1);
			//Dn: one register only (otherwise a line F exception)
			if (mode == 0 && d->nregs != 1)
				return FALSE;
			d->fmt = COMP_FPU_FMT_L;
		}
		else
		{
			d->fmt = (extra >> 10) & 7;
		}
		d->bytes = fmt_bytes[d->fmt];
		if (d->bytes == 0)
			return FALSE;	//extended, packed, FMOVECR
		if (d->opclass == 2 && !fpu_op_supported(d->op))
			return FALSE;
		d->eareg = reg;
		switch (mode)
		{
		case 0:
			if (d->bytes > 4)
				return FALSE;	//D, X
			d->eamode = COMP_FPU_EA_DREG;
			break;
		case 2:
			d->eamode = COMP_FPU_EA_IND;
			break;
		case 3:
		case 4:
			d->eamode = mode == 3 ? COMP_FPU_EA_POSTINC : COMP_FPU_EA_PREDEC;
			d->incr = (reg == 7 && d->bytes == 1) ? 2 : d->bytes;
			break;
		case 5:
			d->eamode = COMP_FPU_EA_DISP;
			d->disp = (uae_s16) do_get_mem_word(ext);
			len += 2;
			break;
		case 6:
			//d8(An,Xn) and the full extension formats
			len += fpu_decode_index(d, ext, FALSE);
			break;
		case 7:
			switch (reg)
			{
			case 0:	//abs.W
				d->eamode = COMP_FPU_EA_ABS;
				d->disp = (uae_s16) do_get_mem_word(ext);
				len += 2;
				break;
			case 1:	//abs.L
				d->eamode = COMP_FPU_EA_ABS;
				d->disp = (do_get_mem_word(ext) << 16) | do_get_mem_word(ext + 1);
				len += 4;
				break;
			case 2:	//d16(PC): relative to the extension word
				if (d->opclass & 1)		//destination
					return FALSE;
				d->eamode = COMP_FPU_EA_ABS;
				d->disp = d->pc + 4 + (uae_s16) do_get_mem_word(ext);
				len += 2;
				break;
			case 3:	//d8(PC,Xn) and the full formats: relative to the extension word
				if (d->opclass & 1)
					return FALSE;
				len += fpu_decode_index(d, ext, TRUE);
				break;
			case 4:	//#imm
				if ((d->opclass & 1) || d->opclass == 6)
					return FALSE;
				d->eamode = COMP_FPU_EA_IMM;
				switch (d->fmt)
				{
				case COMP_FPU_FMT_X:
					d->imm[0] = (do_get_mem_word(ext) << 16) | do_get_mem_word(ext + 1);
					d->imm[1] = (do_get_mem_word(ext + 2) << 16) | do_get_mem_word(ext + 3);
					d->imm[2] = (do_get_mem_word(ext + 4) << 16) | do_get_mem_word(ext + 5);
					len += 12;
					break;
				case COMP_FPU_FMT_D:
					d->imm[1] = (do_get_mem_word(ext + 2) << 16) | do_get_mem_word(ext + 3);
					/* fall through */
				case COMP_FPU_FMT_L:
				case COMP_FPU_FMT_S:
					d->imm[0] = (do_get_mem_word(ext) << 16) | do_get_mem_word(ext + 1);
					len += d->fmt == COMP_FPU_FMT_D ? 8 : 4;
					break;
				case COMP_FPU_FMT_W:
					d->imm[0] = (uae_u32)(uae_s32)(uae_s16) do_get_mem_word(ext);
					len += 2;
					break;
				case COMP_FPU_FMT_B:
					d->imm[0] = (uae_u32)(uae_s32)(uae_s8)(do_get_mem_word(ext) & 0xff);
					len += 2;
					break;
				}
				break;
			default:
				return FALSE;
			}
			break;
		default:
			return FALSE;	//An
		}
		break;
	default:
		return FALSE;	//FMOVE(M) control registers, FMOVEM
	}

	if (d->opclass == 4 || d->opclass == 5)
	{
		//One long per control register
		if (d->eamode == COMP_FPU_EA_POSTINC || d->eamode == COMP_FPU_EA_PREDEC)
			d->incr = 4 * d->nregs;
		if (d->eamode == COMP_FPU_EA_IMM && d->nregs > 1)
		{
			int i;
			for (i = 1; i < d->nregs; i++)
				d->imm[i] = (do_get_mem_word(ext + 2 * i) << 16) | do_get_mem_word(ext + 2 * i + 1);
			len += 4 * (d->nregs - 1);
		}
	}

	if (d->opclass >= 6)
	{
		//FMOVEM.X: no (An)+ to memory, no -(An) from memory. The register order
		//comes from the list mode (the 68040 loads in postincrement order), the
		//68040 swaps the first and last word when storing with a list mode that
		//does not match -(An) (see fpp.c).
		int incr = ((extra >> 11) & 3) == 0 ? -1 : 1;
		int list = extra & 0xff;

		if ((d->opclass == 7 && d->eamode == COMP_FPU_EA_POSTINC)
				|| (d->opclass == 6 && d->eamode == COMP_FPU_EA_PREDEC))
			return FALSE;
		if (d->opclass == 6 && currprefs.cpu_level >= 4)
			incr = 1;
		d->nregs = 0;
		while (list)
		{
			int j = 7;
			while (!(list & (1 << j)))
				j--;
			d->movem_regs[d->nregs++] = incr < 0 ? j : 7 - j;
			list &= ~(1 << j);
		}
		d->movem_swap = d->opclass == 7 && currprefs.cpu_level == 4
				&& ((incr < 0) != (d->eamode == COMP_FPU_EA_PREDEC));
		d->incr = 12 * d->nregs;
	}

	d->next_location = d->location + len;

	if (fpu_is_memory(d))
	{
		if (d->memind)
			d->spec_ind = comp_is_spec_memory_read_long(h->pc, h->specmem);
		if (d->opclass & 1)
			d->spec_mem = comp_is_spec_memory_write_long(h->pc, h->specmem);
		else
			d->spec_mem = comp_is_spec_memory_read_long(h->pc, h->specmem);
	}

	return TRUE;
}

int comp_fpu_supported(const cpu_history* h)
{
	struct comp_fpu_insn d;
	return comp_fpu_decode(h, &d);
}

void comp_macroblock_impl_fpu(union comp_compiler_mb_union* mb);

void comp_macroblock_push_fpu(const struct comp_fpu_insn* insn)
{
	//The compiled code works on the Regs structure: write back and release every mapping
	comp_flush_temp_registers(TRUE);

	//Depends on every register and flag (the slow path saves the flags), never removed
	comp_mb_init(mb,
				comp_macroblock_impl_fpu,
				COMP_COMPILER_MACROBLOCK_REG_ALL | COMP_COMPILER_MACROBLOCK_INTERNAL_FLAG_ALL | COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM,
				COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM);
	mb->fpu.insn = *insn;
}

/**
 * Instruction compiler for the FPU data instructions (F200-F23F), see comp_fpu_decode()
 */
void comp_opcode_FPU(const cpu_history* history, struct comptbl* props) REGPARAM
{
	struct comp_fpu_insn d;

	if (!comp_fpu_decode(history, &d))
	{
		//compile_block() checks comp_fpu_supported() first, this must not happen
		write_log("JIT error: FPU instruction %04x can not be compiled\n", do_get_mem_word(history->location));
		comp_compile_error();
		return;
	}
	comp_macroblock_push_fpu(&d);
}

/**
 * FBF.W (FNOP is FBF.W with displacement 0): never branches and changes nothing
 * on the 68881/68882 and the 68040 (no BSUN for this condition), so nothing is
 * compiled and it does not end the block. Only in the instruction table if
 * comp_fpu_nop_allowed().
 */
void comp_opcode_FPU_NOP(const cpu_history* history, struct comptbl* props) REGPARAM
{
}

int comp_fpu_nop_allowed(void)
{
	return jit_fpu_enabled && (currprefs.cpu_level == 3 || currprefs.cpu_level == 4);
}

/**
 * FBcc.W (F281-F2BF) and FBcc.L (F2C0-F2FF): ends the block like Bcc. The
 * condition is looked up for the FPSR condition codes in a 16 bit mask made
 * from the interpreter's hardware tables (fpp_cond_mask), the IEEE nonaware
 * conditions (bit 4) set BSUN and IOP on NaN like fpp_cond(). Only in the
 * instruction table if comp_fpu_nop_allowed() (FPU present, not the 68060).
 */
extern uae_u32 fpp_cond_mask (int condition);
extern double fpp_jit_sqrt (int op, double src);

void comp_macroblock_impl_fbcc(union comp_compiler_mb_union* mb);

void comp_opcode_FPU_FBCC(const cpu_history* history, struct comptbl* props) REGPARAM
{
	uae_u16* loc = history->location;
	uae_u16 opcode = do_get_mem_word(loc);
	int condition = opcode & 0x3f;
	uae_s32 disp;
	uae_u32 skip;

	if (opcode & 0x40)
	{
		disp = (uae_s32)((do_get_mem_word(loc + 1) << 16) | do_get_mem_word(loc + 2));
		skip = history->pc + 6;
	}
	else
	{
		disp = (uae_s16) do_get_mem_word(loc + 1);
		skip = history->pc + 4;
	}

	//The code works with raw registers: write back and release every mapping
	comp_flush_temp_registers(TRUE);

	comp_mb_init(mb,
				comp_macroblock_impl_fbcc,
				COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM,
				COMP_COMPILER_MACROBLOCK_REG_NO_OPTIM);
	mb->fbcc.mask = fpp_cond_mask(condition);
	mb->fbcc.bsun = (condition & 0x10) != 0;
	mb->fbcc.target = history->pc + 2 + disp;
	mb->fbcc.skip = skip;
}

void comp_macroblock_impl_fbcc(union comp_compiler_mb_union* mb)
{
	uae_u32* not_taken;
	uae_u32* store;

	comp_ppc_lwz(FPU_R(9), (uae_u16) COMP_GET_OFFSET_IN_REGS(fpsr), PPCR_REGS_BASE_MAPPED);

	if (mb->fbcc.bsun)
	{
		//NaN: FPSR |= BSUN | AE_IOP
		uae_u32* no_nan;
		comp_ppc_andis(FPU_R(12), FPU_R(9), 0x0100);
		no_nan = fpu_bc_fwd(FPU_BC_CR0_EQ);
		comp_ppc_ori(FPU_R(12), FPU_R(9), 0x8080);
		comp_ppc_stw(FPU_R(12), (uae_u16) COMP_GET_OFFSET_IN_REGS(fpsr), PPCR_REGS_BASE_MAPPED);
		fpu_patch(no_nan);
	}

	//taken = (mask >> condition codes) & 1
	comp_ppc_rlwinm(FPU_R(10), FPU_R(9), 8, 28, 31, FALSE);
	comp_ppc_liw(FPU_R(11), mb->fbcc.mask);
	comp_ppc_srw(FPU_R(11), FPU_R(11), FPU_R(10), FALSE);
	comp_ppc_andi(FPU_R(11), FPU_R(11), 1);
	not_taken = fpu_bc_fwd(FPU_BC_CR0_EQ);
	comp_ppc_liw(FPU_R(3), mb->fbcc.target);
	store = fpu_b_fwd();
	fpu_patch(not_taken);
	comp_ppc_liw(FPU_R(3), mb->fbcc.skip);
	fpu_patch(store);

	//PC, its host address (like the Bcc code)
	comp_ppc_stw(FPU_R(3), (uae_u16) COMP_GET_OFFSET_IN_REGS(pc), PPCR_REGS_BASE_MAPPED);
	helper_map_physical_mem(FPU_R(3), FPU_R(3), FPU_R(4));
	comp_ppc_stw(FPU_R(3), (uae_u16) COMP_GET_OFFSET_IN_REGS(pc_p), PPCR_REGS_BASE_MAPPED);
	comp_ppc_stw(FPU_R(3), (uae_u16) COMP_GET_OFFSET_IN_REGS(pc_oldp), PPCR_REGS_BASE_MAPPED);
}

/* Writes r8 (and r10 for a double) to the destination of FMOVE <ea> (opclass 3
 * and 5). Long, single and double are written as longs, word and byte as such. */
STATIC_INLINE void fpu_emit_store(const struct comp_fpu_insn* d)
{
	int count = d->fmt == COMP_FPU_FMT_D ? 2 : d->fmt == COMP_FPU_FMT_X ? 3 : 1;
	int size = d->fmt == COMP_FPU_FMT_W ? 2 : d->fmt == COMP_FPU_FMT_B ? 1 : 4;

	if (d->eamode == COMP_FPU_EA_DREG)
	{
		//Word and byte change only the low part of Dn
		if (size == 2)
			comp_ppc_sth(FPU_R(8), FPU_OFF_REG(d->eareg) + 2, PPCR_REGS_BASE_MAPPED);
		else if (size == 1)
			comp_ppc_stb(FPU_R(8), FPU_OFF_REG(d->eareg) + 3, PPCR_REGS_BASE_MAPPED);
		else
			comp_ppc_stw(FPU_R(8), FPU_OFF_REG(d->eareg), PPCR_REGS_BASE_MAPPED);
		return;
	}

	fpu_emit_address(d);
	if (d->spec_mem)
		comp_ppc_addi(FPU_R(6), PPCR_REGS_BASE_MAPPED,
				(uae_u16)(COMP_GET_OFFSET_IN_REGS(jit_mem_bounce_wr) + JIT_MEM_BOUNCE_MID));
	else
		helper_emit_checked_map(FPU_R(5), FPU_R(6), FPU_R(7), JIT_MAP_WRITE, 0, 0);
	if (size == 2)
		comp_ppc_sth(FPU_R(8), 0, FPU_R(6));
	else if (size == 1)
		comp_ppc_stb(FPU_R(8), 0, FPU_R(6));
	else
		comp_ppc_stw(FPU_R(8), 0, FPU_R(6));
	if (count >= 2)
		comp_ppc_stw(FPU_R(10), 4, FPU_R(6));
	if (count == 3)
		comp_ppc_stw(FPU_R(12), 8, FPU_R(6));
	if (d->spec_mem)
	{
		comp_ppc_stw(FPU_R(5), (uae_u16) COMP_GET_OFFSET_IN_REGS(jit_mem_addr), PPCR_REGS_BASE_MAPPED);
		helper_call_jit_mem_slow_stub(JIT_MEM_SLOW_PARAM(1, count, size, 0, size));
	}
	else
	{
		//The direct write is done when CR7 EQ is clear
		uae_u32* skip = fpu_bc_fwd(PPC_B_CR7_NE);
		helper_call_jit_mem_slow_stub(JIT_MEM_SLOW_PARAM(1, count, size, 0, size));
		fpu_patch(skip);
	}
	fpu_emit_areg_update(d);
}

/* Rounding precision handling of an operation: 0 = never single, 1 = always
 * single (FSxxx), 2 = single if FPCR says so (bits 7-6 = 01). For 2 this emits
 * the test and returns the branch that skips the single precision code. */
STATIC_INLINE uae_u32* fpu_if_single(int mode)
{
	if (mode != 2)
		return NULL;
	comp_ppc_rlwinm(FPU_R(12), FPU_R(4), 0, 24, 25, FALSE);
	comp_ppc_cmplwi(0, FPU_R(12), 0x40);
	return fpu_bc_fwd(FPU_BC_CR0_NE);
}

void comp_macroblock_impl_fpu(union comp_compiler_mb_union* mb)
{
	const struct comp_fpu_insn* d = &mb->fpu.insn;
	uae_u32* to_end;
	uae_u32* stay;
	int i;

	fpu_slow_count = 0;

	//FPCR: no exception enabled, any rounding mode and precision
	//(the 68040's lowest 4 bits do not matter), it stays in r4
	comp_ppc_lwz(FPU_R(4), (uae_u16) COMP_GET_OFFSET_IN_REGS(fpcr), PPCR_REGS_BASE_MAPPED);
	if (d->opclass < 4)
	{
		comp_ppc_andi(FPU_R(9), FPU_R(4), 0xff00);
		fpu_bc_slow(FPU_BC_CR0_NE);
	}

	if (d->opclass >= 6)
	{
		//FMOVEM.X: first everything that can fail (conversions, into jit_fp_stage),
		//then the writes. r5 = the lowest address ((An) for -(An): An - 12 * n).
		int n = d->nregs;
		int k;
		uae_u32 mask = 0;

		for (k = 0; k < n; k++)
			mask |= 1 << d->movem_regs[k];

		fpu_emit_address(d);

		if (d->opclass == 7)
		{
			//68040: T0 traces it, the interpreter does that
			if (currprefs.cpu_level == 4)
			{
				comp_ppc_lbz(FPU_R(9), (uae_u16) COMP_GET_OFFSET_IN_REGS(t0), PPCR_REGS_BASE_MAPPED);
				comp_ppc_cmplwi(0, FPU_R(9), 0);
				fpu_bc_slow(FPU_BC_CR0_NE);
			}
			//A register with the 80 bits from FMOVEM: interpreter
			comp_ppc_liw(FPU_R(12), (uae_u32) &fp_exten_valid);
			comp_ppc_lbz(FPU_R(11), 0, FPU_R(12));
			comp_ppc_andi(FPU_R(11), FPU_R(11), (uae_u16) mask);
			fpu_bc_slow(FPU_BC_CR0_NE);

			for (k = 0; k < n; k++)
			{
				comp_ppc_lwz(FPU_R(8), FPU_OFF_FP(d->movem_regs[k]), PPCR_REGS_BASE_MAPPED);
				comp_ppc_lwz(FPU_R(10), FPU_OFF_FP(d->movem_regs[k]) + 4, PPCR_REGS_BASE_MAPPED);
				fpu_emit_double_to_ext();
				comp_ppc_stw(FPU_R(8), FPU_OFF_STAGE(k * 3), PPCR_REGS_BASE_MAPPED);
				comp_ppc_stw(FPU_R(10), FPU_OFF_STAGE(k * 3 + 1), PPCR_REGS_BASE_MAPPED);
				comp_ppc_stw(FPU_R(12), FPU_OFF_STAGE(k * 3 + 2), PPCR_REGS_BASE_MAPPED);
			}

			//No slow path from here
			for (k = 0; k < n; k++)
			{
				int off = d->eamode == COMP_FPU_EA_PREDEC ? (n - 1 - k) * 12 : k * 12;
				int first = d->movem_swap ? 2 : 0;

				comp_ppc_addi(FPU_R(4), FPU_R(5), (uae_u16) off);
				if (d->spec_mem)
					comp_ppc_addi(FPU_R(6), PPCR_REGS_BASE_MAPPED,
							(uae_u16)(COMP_GET_OFFSET_IN_REGS(jit_mem_bounce_wr) + JIT_MEM_BOUNCE_MID));
				else
					helper_emit_checked_map(FPU_R(4), FPU_R(6), FPU_R(7), JIT_MAP_WRITE, 0, 0);
				comp_ppc_lwz(FPU_R(8), FPU_OFF_STAGE(k * 3 + first), PPCR_REGS_BASE_MAPPED);
				comp_ppc_lwz(FPU_R(10), FPU_OFF_STAGE(k * 3 + 1), PPCR_REGS_BASE_MAPPED);
				comp_ppc_lwz(FPU_R(12), FPU_OFF_STAGE(k * 3 + 2 - first), PPCR_REGS_BASE_MAPPED);
				comp_ppc_stw(FPU_R(8), 0, FPU_R(6));
				comp_ppc_stw(FPU_R(10), 4, FPU_R(6));
				comp_ppc_stw(FPU_R(12), 8, FPU_R(6));
				if (d->spec_mem)
				{
					comp_ppc_stw(FPU_R(4), (uae_u16) COMP_GET_OFFSET_IN_REGS(jit_mem_addr), PPCR_REGS_BASE_MAPPED);
					helper_call_jit_mem_slow_stub(JIT_MEM_SLOW_PARAM(1, 3, 4, 0, 4));
				}
				else
				{
					uae_u32* skip = fpu_bc_fwd(PPC_B_CR7_NE);
					helper_call_jit_mem_slow_stub(JIT_MEM_SLOW_PARAM(1, 3, 4, 0, 4));
					fpu_patch(skip);
				}
			}
		}
		else
		{
			for (k = 0; k < n; k++)
			{
				comp_ppc_addi(FPU_R(4), FPU_R(5), (uae_u16)(k * 12));
				if (d->spec_mem)
				{
					comp_ppc_stw(FPU_R(4), (uae_u16) COMP_GET_OFFSET_IN_REGS(jit_mem_addr), PPCR_REGS_BASE_MAPPED);
					helper_call_jit_mem_slow_stub(JIT_MEM_SLOW_PARAM(0, 3, 4, 0, 0));
					comp_ppc_addi(FPU_R(6), PPCR_REGS_BASE_MAPPED,
							(uae_u16)(COMP_GET_OFFSET_IN_REGS(jit_mem_bounce_rd) + JIT_MEM_BOUNCE_MID));
				}
				else
				{
					helper_emit_checked_map(FPU_R(4), FPU_R(6), FPU_R(7), JIT_MAP_READ, 3, 4);
				}
				comp_ppc_lwz(FPU_R(8), 0, FPU_R(6));
				comp_ppc_lwz(FPU_R(10), 4, FPU_R(6));
				comp_ppc_lwz(FPU_R(12), 8, FPU_R(6));
				fpu_emit_ext_to_double();
				comp_ppc_stw(FPU_R(8), FPU_OFF_STAGE(k * 2), PPCR_REGS_BASE_MAPPED);
				comp_ppc_stw(FPU_R(10), FPU_OFF_STAGE(k * 2 + 1), PPCR_REGS_BASE_MAPPED);
			}

			//No slow path from here
			for (k = 0; k < n; k++)
			{
				comp_ppc_lwz(FPU_R(8), FPU_OFF_STAGE(k * 2), PPCR_REGS_BASE_MAPPED);
				comp_ppc_lwz(FPU_R(10), FPU_OFF_STAGE(k * 2 + 1), PPCR_REGS_BASE_MAPPED);
				comp_ppc_stw(FPU_R(8), FPU_OFF_FP(d->movem_regs[k]), PPCR_REGS_BASE_MAPPED);
				comp_ppc_stw(FPU_R(10), FPU_OFF_FP(d->movem_regs[k]) + 4, PPCR_REGS_BASE_MAPPED);
			}
			//The loaded values are exact doubles: no 80 bit copies
			comp_ppc_liw(FPU_R(12), (uae_u32) &fp_exten_valid);
			comp_ppc_lbz(FPU_R(11), 0, FPU_R(12));
			comp_ppc_andi(FPU_R(11), FPU_R(11), (uae_u16)(~mask & 0xff));
			comp_ppc_stb(FPU_R(11), 0, FPU_R(12));
		}
		fpu_emit_areg_update(d);
	}
	else if (d->opclass == 4)
	{
		//FMOVE(M).L <ea>,FPCR/FPSR/FPIAR: the values in r8, r10, r12 (in the
		//order FPCR, FPSR, FPIAR, one long each, ascending addresses)
		static const int valreg[3] = { 8, 10, 12 };
		int k = 0;

		switch (d->eamode)
		{
		case COMP_FPU_EA_DREG:
			comp_ppc_lwz(FPU_R(8), FPU_OFF_REG(d->eareg), PPCR_REGS_BASE_MAPPED);
			break;
		case COMP_FPU_EA_IMM:
			for (k = 0; k < d->nregs; k++)
				comp_ppc_liw(FPU_R(valreg[k]), d->imm[k]);
			break;
		default:
			fpu_emit_address(d);
			if (d->spec_mem)
			{
				comp_ppc_stw(FPU_R(5), (uae_u16) COMP_GET_OFFSET_IN_REGS(jit_mem_addr), PPCR_REGS_BASE_MAPPED);
				helper_call_jit_mem_slow_stub(JIT_MEM_SLOW_PARAM(0, d->nregs, 4, 0, 0));
				comp_ppc_addi(FPU_R(6), PPCR_REGS_BASE_MAPPED,
						(uae_u16)(COMP_GET_OFFSET_IN_REGS(jit_mem_bounce_rd) + JIT_MEM_BOUNCE_MID));
			}
			else
			{
				helper_emit_checked_map(FPU_R(5), FPU_R(6), FPU_R(7), JIT_MAP_READ, d->nregs, 4);
			}
			for (k = 0; k < d->nregs; k++)
				comp_ppc_lwz(FPU_R(valreg[k]), k * 4, FPU_R(6));
			break;
		}

		//Only the bits that exist (FPCR_MASK, set_fpsr())
		k = 0;
		if (d->ctrlmask & 4)
		{
			if (currprefs.cpu_level == 4)
				comp_ppc_rlwinm(FPU_R(valreg[k]), FPU_R(valreg[k]), 0, 16, 31, FALSE);
			else
				comp_ppc_rlwinm(FPU_R(valreg[k]), FPU_R(valreg[k]), 0, 16, 27, FALSE);
			comp_ppc_stw(FPU_R(valreg[k]), (uae_u16) COMP_GET_OFFSET_IN_REGS(fpcr), PPCR_REGS_BASE_MAPPED);
			k++;
		}
		if (d->ctrlmask & 2)
		{
			comp_ppc_rlwinm(FPU_R(valreg[k]), FPU_R(valreg[k]), 0, 4, 28, FALSE);
			comp_ppc_stw(FPU_R(valreg[k]), (uae_u16) COMP_GET_OFFSET_IN_REGS(fpsr), PPCR_REGS_BASE_MAPPED);
			k++;
		}
		if (d->ctrlmask & 1)
			comp_ppc_stw(FPU_R(valreg[k]), (uae_u16) COMP_GET_OFFSET_IN_REGS(fpiar), PPCR_REGS_BASE_MAPPED);
		fpu_emit_areg_update(d);
	}
	else if (d->opclass == 5)
	{
		//FMOVE(M).L FPCR/FPSR/FPIAR,<ea>. The 68040 traces it to memory in T0
		//mode: interpreter.
		static const int valreg[3] = { 8, 10, 12 };
		int k = 0;

		if (currprefs.cpu_level == 4 && d->eamode != COMP_FPU_EA_DREG)
		{
			comp_ppc_lbz(FPU_R(9), (uae_u16) COMP_GET_OFFSET_IN_REGS(t0), PPCR_REGS_BASE_MAPPED);
			comp_ppc_cmplwi(0, FPU_R(9), 0);
			fpu_bc_slow(FPU_BC_CR0_NE);
		}
		if (d->ctrlmask & 4)
			comp_ppc_mr(FPU_R(valreg[k++]), FPU_R(4), FALSE);
		if (d->ctrlmask & 2)
			comp_ppc_lwz(FPU_R(valreg[k++]), (uae_u16) COMP_GET_OFFSET_IN_REGS(fpsr), PPCR_REGS_BASE_MAPPED);
		if (d->ctrlmask & 1)
			comp_ppc_lwz(FPU_R(valreg[k++]), (uae_u16) COMP_GET_OFFSET_IN_REGS(fpiar), PPCR_REGS_BASE_MAPPED);

		if (d->eamode == COMP_FPU_EA_DREG)
		{
			comp_ppc_stw(FPU_R(8), FPU_OFF_REG(d->eareg), PPCR_REGS_BASE_MAPPED);
		}
		else
		{
			fpu_emit_address(d);
			if (d->spec_mem)
				comp_ppc_addi(FPU_R(6), PPCR_REGS_BASE_MAPPED,
						(uae_u16)(COMP_GET_OFFSET_IN_REGS(jit_mem_bounce_wr) + JIT_MEM_BOUNCE_MID));
			else
				helper_emit_checked_map(FPU_R(5), FPU_R(6), FPU_R(7), JIT_MAP_WRITE, 0, 0);
			for (k = 0; k < d->nregs; k++)
				comp_ppc_stw(FPU_R(valreg[k]), k * 4, FPU_R(6));
			if (d->spec_mem)
			{
				comp_ppc_stw(FPU_R(5), (uae_u16) COMP_GET_OFFSET_IN_REGS(jit_mem_addr), PPCR_REGS_BASE_MAPPED);
				helper_call_jit_mem_slow_stub(JIT_MEM_SLOW_PARAM(1, d->nregs, 4, 0, 4));
			}
			else
			{
				uae_u32* skip = fpu_bc_fwd(PPC_B_CR7_NE);
				helper_call_jit_mem_slow_stub(JIT_MEM_SLOW_PARAM(1, d->nregs, 4, 0, 4));
				fpu_patch(skip);
			}
			fpu_emit_areg_update(d);
		}
	}
	else if (d->opclass == 3)
	{
		//FMOVE FPn,<ea>: r8 (r10) = the converted value
		comp_ppc_lwz(FPU_R(8), FPU_OFF_FP(d->fpreg), PPCR_REGS_BASE_MAPPED);
		switch (d->fmt)
		{
		case COMP_FPU_FMT_D:
			comp_ppc_lwz(FPU_R(10), FPU_OFF_FP(d->fpreg) + 4, PPCR_REGS_BASE_MAPPED);
			fpu_check_double_z(FPU_R(8), FPU_R(10), FPU_R(9));
			break;
		case COMP_FPU_FMT_X:
			//from_exten() of the double, the FMOVEM copy of the 80 bits is not used
			comp_ppc_lwz(FPU_R(10), FPU_OFF_FP(d->fpreg) + 4, PPCR_REGS_BASE_MAPPED);
			fpu_emit_double_to_ext();
			break;
		case COMP_FPU_FMT_S:
			//No exception: zero or 2^-124 <= |x| < 2^127 (exponent 0x383..0x47d)
			{
				uae_u32* ok;
				comp_ppc_rlwinm(FPU_R(9), FPU_R(8), 12, 21, 31, FALSE);
				comp_ppc_addi(FPU_R(9), FPU_R(9), (uae_u16) -0x383);
				comp_ppc_cmplwi(0, FPU_R(9), 0x47d - 0x383);
				ok = fpu_bc_fwd(PPC_B_CR_TMP0_LE);
				comp_ppc_lwz(FPU_R(10), FPU_OFF_FP(d->fpreg) + 4, PPCR_REGS_BASE_MAPPED);
				comp_ppc_rlwinm(FPU_R(9), FPU_R(8), 0, 1, 31, FALSE);
				comp_ppc_or(FPU_R(9), FPU_R(9), FPU_R(10), TRUE);
				fpu_bc_slow(FPU_BC_CR0_NE);
				fpu_patch(ok);
			}
			comp_ppc_lfd(1, FPU_OFF_FP(d->fpreg), PPCR_REGS_BASE_MAPPED);
			fpu_set_rounding();
			comp_ppc_frsp(1, 1);
			fpu_restore_rounding();
			comp_ppc_stfs(1, FPU_OFF_TMP, PPCR_REGS_BASE_MAPPED);
			comp_ppc_lwz(FPU_R(8), FPU_OFF_TMP, PPCR_REGS_BASE_MAPPED);
			break;
		default:	//L, W, B
			//No exception: |x| < 127, 32767, 2147483647 (like the interpreter's
			//fpp_move_out_exceptions, NaN fails the compare too), rounded in the
			//FPCR mode (nearest: to even) like the interpreter. Word and byte use
			//the low part.
			comp_ppc_lfd(1, FPU_OFF_FP(d->fpreg), PPCR_REGS_BASE_MAPPED);
			comp_ppc_liw(FPU_R(9), (uae_u32) &jit_fpu_int_limit[
					d->fmt == COMP_FPU_FMT_B ? 0 : d->fmt == COMP_FPU_FMT_W ? 1 : 2]);
			comp_ppc_lfd(2, 0, FPU_R(9));
			comp_ppc_fabs(0, 1);
			comp_ppc_fcmpu(1, 0, 2);
			fpu_bc_slow(0x0084);			//not cr1 LT
			fpu_set_rounding();
			comp_ppc_fctiw(1, 1);
			fpu_restore_rounding();
			comp_ppc_stfd(1, FPU_OFF_TMP, PPCR_REGS_BASE_MAPPED);
			comp_ppc_lwz(FPU_R(8), FPU_OFF_TMP + 4, PPCR_REGS_BASE_MAPPED);
			break;
		}

		//No slow path from here: write the value
		fpu_emit_store(d);

		//Clear the exception status byte, the condition codes stay
		comp_ppc_lwz(FPU_R(11), (uae_u16) COMP_GET_OFFSET_IN_REGS(fpsr), PPCR_REGS_BASE_MAPPED);
		comp_ppc_lis(FPU_R(12), 0x0fff);
		comp_ppc_ori(FPU_R(12), FPU_R(12), 0x00f8);
		comp_ppc_and(FPU_R(11), FPU_R(11), FPU_R(12), FALSE);
		comp_ppc_stw(FPU_R(11), (uae_u16) COMP_GET_OFFSET_IN_REGS(fpsr), PPCR_REGS_BASE_MAPPED);
		fpu_emit_fpiar(d);
	}
	else
	{
		int op = d->op;
		int cmp = op == 0x38;
		int tst = op == 0x3a;
		int dyadic = fpu_op_dyadic(op);
		int division = op == 0x20 || op == 0x60 || op == 0x64;			//FDIV, FSDIV, FDDIV
		int multiplication = op == 0x23 || op == 0x63 || op == 0x67;	//FMUL, FSMUL, FDMUL
		int fintrz = op == 0x03;
		int fint = op == 0x01;
		int sqrtop = op == 0x04 || op == 0x41 || op == 0x45;
		//Single precision (see fpu_if_single): FSxxx always, FDxxx never, the others per FPCR.
		//prec: round the result to single, range: then the result must lie inside the
		//single range (otherwise the interpreter works out the exception flags).
		//FINTRZ ignores the precision, but the range test still applies to it.
		int range = (op & 0x40) ? !(op & 0x04) : 2;
		int prec = (fintrz || fint || sqrtop) ? 0 : range;	//FSQRT: rounded by fpp_jit_sqrt()

		//Source in f1, its raw (high) word in r8
		if (d->eamode == COMP_FPU_EA_FPREG)
		{
			comp_ppc_lwz(FPU_R(8), FPU_OFF_FP(d->srcfp), PPCR_REGS_BASE_MAPPED);
			if (division)
			{
				fpu_check_double(FPU_R(8), FPU_R(9));
			}
			else
			{
				comp_ppc_lwz(FPU_R(10), FPU_OFF_FP(d->srcfp) + 4, PPCR_REGS_BASE_MAPPED);
				fpu_check_double_z(FPU_R(8), FPU_R(10), FPU_R(9));
			}
			comp_ppc_lfd(1, FPU_OFF_FP(d->srcfp), PPCR_REGS_BASE_MAPPED);
		}
		else
		{
			fpu_emit_load_source(d, division);
		}

		//Destination in f2, its high word in r9
		if (dyadic || cmp)
		{
			comp_ppc_lwz(FPU_R(9), FPU_OFF_FP(d->fpreg), PPCR_REGS_BASE_MAPPED);
			comp_ppc_lwz(FPU_R(10), FPU_OFF_FP(d->fpreg) + 4, PPCR_REGS_BASE_MAPPED);
			fpu_check_double_z(FPU_R(9), FPU_R(10), FPU_R(11));
			comp_ppc_lfd(2, FPU_OFF_FP(d->fpreg), PPCR_REGS_BASE_MAPPED);
		}

		//r9 = condition codes (N/Z), f3 = result
		if (cmp)
		{
			uae_u32* skip;

			//dst - src: Z if equal, N if dst < src (no NaN here)
			comp_ppc_fcmpu(1, 2, 1);

			//Two zeros: the interpreter sets N from the sign of dst, leave it to that
			comp_ppc_rlwinm(FPU_R(11), FPU_R(9), 0, 1, 11, TRUE);
			skip = fpu_bc_fwd(FPU_BC_CR0_NE);
			fpu_bc_slow(PPC_B_CR_TMP1_EQ);
			fpu_patch(skip);

			comp_ppc_mfcr(FPU_R(12));
			comp_ppc_rlwinm(FPU_R(9), FPU_R(12), 0, 4, 4, FALSE);	//cr1 LT -> 0x08000000
			comp_ppc_rlwinm(FPU_R(11), FPU_R(12), 1, 5, 5, FALSE);	//cr1 EQ -> 0x04000000
			comp_ppc_or(FPU_R(9), FPU_R(9), FPU_R(11), FALSE);
		}
		else if (tst)
		{
			//N: the sign of the source, Z: zero source
			comp_ppc_rlwinm(FPU_R(9), FPU_R(8), 28, 4, 4, FALSE);
			switch (d->eamode == COMP_FPU_EA_FPREG ? COMP_FPU_FMT_D : d->fmt)
			{
			case COMP_FPU_FMT_X:	//converted to a double already
			case COMP_FPU_FMT_D:
				fpu_emit_z_from_double(FPU_R(8), FPU_R(11));
				break;
			case COMP_FPU_FMT_S:
				{
					uae_u32* skip;
					comp_ppc_rlwinm(FPU_R(11), FPU_R(8), 0, 1, 8, TRUE);
					skip = fpu_bc_fwd(FPU_BC_CR0_NE);
					comp_ppc_oris(FPU_R(9), FPU_R(9), 0x0400);
					fpu_patch(skip);
				}
				break;
			default:
				{
					uae_u32* skip;
					comp_ppc_cmplwi(0, FPU_R(8), 0);
					skip = fpu_bc_fwd(FPU_BC_CR0_NE);
					comp_ppc_oris(FPU_R(9), FPU_R(9), 0x0400);
					fpu_patch(skip);
				}
				break;
			}
		}
		else
		{
			//The dyadic operations and the rounding to single use the FPCR mode
			//(FMOVE/FABS/FNEG are exact, FINTRZ rounds toward zero by itself)
			int rounds = dyadic || prec;
			if (rounds)
				fpu_set_rounding();
			switch (op)
			{
			case 0x00: case 0x40: case 0x44: comp_ppc_fmr(3, 1); break;
			case 0x18: case 0x58: case 0x5c: comp_ppc_fabs(3, 1); break;
			case 0x1a: case 0x5a: case 0x5e: comp_ppc_fneg(3, 1); break;
			case 0x20: case 0x60: case 0x64: comp_ppc_fdiv(3, 2, 1); break;
			case 0x22: case 0x62: case 0x66: comp_ppc_fadd(3, 2, 1); break;
			case 0x23: case 0x63: case 0x67: comp_ppc_fmul(3, 2, 1); break;
			case 0x28: case 0x68: case 0x6c: comp_ppc_fsub(3, 2, 1); break;
			case 0x01:
				{
					//FINT in the FPCR rounding mode like fp_round_int(): |x| >= 2^52
					//is an integer already, a zero stays (with its sign), 0 < |x| < 1
					//can give a zero with flags: interpreter. Otherwise x + 2^52 - 2^52
					//(x - 2^52 + 2^52 for negative x) rounds it in the host FPU's mode.
					uae_u32* big;
					uae_u32* small;
					uae_u32* done;
					uae_u32* positive;

					comp_ppc_stfd(1, FPU_OFF_TMP, PPCR_REGS_BASE_MAPPED);
					comp_ppc_lwz(FPU_R(12), FPU_OFF_TMP, PPCR_REGS_BASE_MAPPED);
					comp_ppc_rlwinm(FPU_R(11), FPU_R(12), 12, 21, 31, FALSE);
					comp_ppc_cmplwi(0, FPU_R(11), 0x433);
					big = fpu_bc_fwd(0x0080);			//bge
					comp_ppc_cmplwi(0, FPU_R(11), 0x3ff);
					small = fpu_bc_fwd(0x0180);			//blt
					comp_ppc_liw(FPU_R(11), (uae_u32) &jit_fpu_2p52);
					comp_ppc_lfd(0, 0, FPU_R(11));
					comp_ppc_andis(FPU_R(11), FPU_R(12), 0x8000);
					positive = fpu_bc_fwd(FPU_BC_CR0_EQ);
					comp_ppc_fneg(0, 0);
					fpu_patch(positive);
					fpu_set_rounding();
					comp_ppc_fadd(3, 1, 0);
					comp_ppc_fsub(3, 3, 0);
					fpu_restore_rounding();
					done = fpu_b_fwd();
					fpu_patch(small);
					comp_ppc_cmplwi(0, FPU_R(11), 0);
					fpu_bc_slow(FPU_BC_CR0_NE);
					fpu_patch(big);
					comp_ppc_fmr(3, 1);
					fpu_patch(done);
				}
				break;
			case 0x04: case 0x41: case 0x45:
				//FSQRT: a negative number is an operand error (NaN): interpreter.
				//fpp_jit_sqrt() is the interpreter's own calculation. The call
				//destroys the volatile registers: FPCR is loaded again.
				comp_ppc_fsub(0, 1, 1);				//+0 (f1 is finite)
				comp_ppc_fcmpu(1, 1, 0);
				fpu_bc_slow(0x0184);				//cr1 LT
				if (fpu_is_memory(d))		//r5: the address for the (An)+/-(An) update
					comp_ppc_stw(FPU_R(5), FPU_OFF_TMP + 12, PPCR_REGS_BASE_MAPPED);
				comp_ppc_li(PPCR_PARAM1_MAPPED, op);
				comp_ppc_call(PPCR_SPECTMP_MAPPED, (uae_uintptr) fpp_jit_sqrt);
				comp_ppc_fmr(3, 1);
				comp_ppc_lwz(FPU_R(4), (uae_u16) COMP_GET_OFFSET_IN_REGS(fpcr), PPCR_REGS_BASE_MAPPED);
				if (fpu_is_memory(d))
					comp_ppc_lwz(FPU_R(5), FPU_OFF_TMP + 12, PPCR_REGS_BASE_MAPPED);
				break;
			case 0x03:
				{
					//FINTRZ: |x| >= 2^52 is an integer already, a zero stays (with its
					//sign), 0 < |x| < 1 gives a zero with flags: interpreter. Otherwise
					//(|x| + 2^52 - 2^52 toward zero) with the sign of x.
					uae_u32* big;
					uae_u32* small;
					uae_u32* done;
					uae_u32* positive;

					comp_ppc_stfd(1, FPU_OFF_TMP, PPCR_REGS_BASE_MAPPED);
					comp_ppc_lwz(FPU_R(12), FPU_OFF_TMP, PPCR_REGS_BASE_MAPPED);
					comp_ppc_rlwinm(FPU_R(11), FPU_R(12), 12, 21, 31, FALSE);
					comp_ppc_cmplwi(0, FPU_R(11), 0x433);
					big = fpu_bc_fwd(0x0080);			//bge
					comp_ppc_cmplwi(0, FPU_R(11), 0x3ff);
					small = fpu_bc_fwd(0x0180);			//blt
					comp_ppc_liw(FPU_R(11), (uae_u32) &jit_fpu_2p52);
					comp_ppc_lfd(0, 0, FPU_R(11));
					comp_ppc_fabs(3, 1);
					comp_ppc_mtfsfi(7, 1);
					comp_ppc_fadd(3, 3, 0);
					comp_ppc_fsub(3, 3, 0);
					comp_ppc_mtfsfi(7, 0);
					comp_ppc_andis(FPU_R(11), FPU_R(12), 0x8000);
					positive = fpu_bc_fwd(FPU_BC_CR0_EQ);
					comp_ppc_fneg(3, 3);
					fpu_patch(positive);
					done = fpu_b_fwd();
					fpu_patch(small);
					comp_ppc_cmplwi(0, FPU_R(11), 0);
					fpu_bc_slow(FPU_BC_CR0_NE);
					fpu_patch(big);
					comp_ppc_fmr(3, 1);
					fpu_patch(done);
				}
				break;
			}
			if (prec)
			{
				uae_u32* skip = fpu_if_single(prec);
				comp_ppc_fmr(4, 3);		//the double result, for the zero test below
				comp_ppc_frsp(3, 3);
				if (skip)
					fpu_patch(skip);
			}
			if (rounds)
				fpu_restore_rounding();
			if (dyadic)
			{
				//The result must be zero or normal too
				comp_ppc_stfd(3, FPU_OFF_TMP, PPCR_REGS_BASE_MAPPED);
				comp_ppc_lwz(FPU_R(8), FPU_OFF_TMP, PPCR_REGS_BASE_MAPPED);
				comp_ppc_lwz(FPU_R(10), FPU_OFF_TMP + 4, PPCR_REGS_BASE_MAPPED);
				fpu_check_double_z(FPU_R(8), FPU_R(10), FPU_R(11));

				//FMUL/FDIV: a zero result is exact only from a zero operand,
				//otherwise it underflowed (UNFL, INEX for the interpreter)
				if (division || multiplication)
				{
					uae_u32* ok_nonzero;
					uae_u32* ok_dst;
					uae_u32* ok_src = NULL;

					comp_ppc_rlwinm(FPU_R(11), FPU_R(8), 0, 1, 11, TRUE);
					ok_nonzero = fpu_bc_fwd(FPU_BC_CR0_NE);
					comp_ppc_fsub(0, 1, 1);				//+0 (f1 is finite)
					comp_ppc_fcmpu(1, 2, 0);
					ok_dst = fpu_bc_fwd(PPC_B_CR_TMP1_EQ);
					if (multiplication)
					{
						comp_ppc_fcmpu(1, 1, 0);
						ok_src = fpu_bc_fwd(PPC_B_CR_TMP1_EQ);
					}
					fpu_bc_slow(0x0280);				//branch always
					fpu_patch(ok_nonzero);
					fpu_patch(ok_dst);
					if (ok_src)
						fpu_patch(ok_src);
				}
			}

			//Single precision: 2^-125 <= |result| < 2^127 (exponent 0x382..0x47d),
			//like the interpreter's FLT_MIN/FLT_MAX test. A zero is fine if it is
			//exact: the interpreter's exception code finds no flags then. It is
			//exact if the double result was zero already (FINTRZ: always, a
			//nonzero source below 1 went to the slow path).
			if (range)
			{
				uae_u32* skip;
				uae_u32* nonzero;
				uae_u32* ok;
				if (!dyadic)
				{
					comp_ppc_stfd(3, FPU_OFF_TMP, PPCR_REGS_BASE_MAPPED);
					comp_ppc_lwz(FPU_R(8), FPU_OFF_TMP, PPCR_REGS_BASE_MAPPED);
				}
				skip = fpu_if_single(range);
				comp_ppc_rlwinm(FPU_R(11), FPU_R(8), 0, 1, 11, TRUE);
				nonzero = fpu_bc_fwd(FPU_BC_CR0_NE);
				if (prec)
				{
					//Zero after rounding to single: was the double zero? (f4 is finite)
					comp_ppc_fsub(0, 4, 4);
					comp_ppc_fcmpu(1, 4, 0);
					fpu_bc_slow(0x0086);			//cr1 NE
				}
				ok = fpu_b_fwd();
				fpu_patch(nonzero);
				comp_ppc_rlwinm(FPU_R(11), FPU_R(8), 12, 21, 31, FALSE);
				comp_ppc_addi(FPU_R(11), FPU_R(11), (uae_u16) -0x382);
				comp_ppc_cmplwi(0, FPU_R(11), 0x47d - 0x382);
				fpu_bc_slow(FPU_BC_CR0_GT);
				fpu_patch(ok);
				if (skip)
					fpu_patch(skip);
			}

			//No slow path from here: store the result
			comp_ppc_stfd(3, FPU_OFF_FP(d->fpreg), PPCR_REGS_BASE_MAPPED);
			if (!dyadic)
				comp_ppc_lwz(FPU_R(8), FPU_OFF_FP(d->fpreg), PPCR_REGS_BASE_MAPPED);
			comp_ppc_rlwinm(FPU_R(9), FPU_R(8), 28, 4, 4, FALSE);	//N: sign of the result
			fpu_emit_z_from_double(FPU_R(8), FPU_R(11));			//Z: zero result

			//The register no longer holds what FMOVEM loaded
			comp_ppc_liw(FPU_R(12), (uae_u32) &fp_exten_valid);
			comp_ppc_lbz(FPU_R(11), 0, FPU_R(12));
			comp_ppc_andi(FPU_R(11), FPU_R(11), (uae_u16)(~(1 << d->fpreg) & 0xff));
			comp_ppc_stb(FPU_R(11), 0, FPU_R(12));
		}

		//FPSR: clear the condition codes and the exception status byte, set the new condition codes
		comp_ppc_lwz(FPU_R(11), (uae_u16) COMP_GET_OFFSET_IN_REGS(fpsr), PPCR_REGS_BASE_MAPPED);
		comp_ppc_lis(FPU_R(12), 0x00ff);
		comp_ppc_ori(FPU_R(12), FPU_R(12), 0x00f8);
		comp_ppc_and(FPU_R(11), FPU_R(11), FPU_R(12), FALSE);
		comp_ppc_or(FPU_R(11), FPU_R(11), FPU_R(9), FALSE);
		comp_ppc_stw(FPU_R(11), (uae_u16) COMP_GET_OFFSET_IN_REGS(fpsr), PPCR_REGS_BASE_MAPPED);
		fpu_emit_fpiar(d);
		fpu_emit_areg_update(d);
	}

	to_end = fpu_b_fwd();

	//Slow path: the interpreter executes the whole instruction
	for (i = 0; i < fpu_slow_count; i++)
		fpu_patch(fpu_slow_branch[i]);

	comp_ppc_save_flags();
	comp_ppc_load_pc(d->pc, d->location);

	comp_ppc_liw(PPCR_PARAM1_MAPPED, d->opcode);
	comp_ppc_mr(PPCR_PARAM2_MAPPED, PPCR_REGS_BASE_MAPPED, FALSE);
	comp_ppc_call(PPCR_SPECTMP_MAPPED, (uae_uintptr) cpufunctbl[d->opcode]);

	//An exception (PC is not at the next instruction): leave the block
	comp_ppc_lwz(FPU_R(3), (uae_u16) COMP_GET_OFFSET_IN_REGS(pc_p), PPCR_REGS_BASE_MAPPED);
	comp_ppc_liw(FPU_R(4), d->next_location);
	comp_ppc_cmplw(0, FPU_R(3), FPU_R(4));
	stay = fpu_bc_fwd(FPU_BC_CR0_EQ);
	comp_ppc_return_from_block(scaled_cycles(50000));
	fpu_patch(stay);

	fpu_patch(to_end);
}
