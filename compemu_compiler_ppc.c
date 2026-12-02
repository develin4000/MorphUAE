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
void comp_macroblock_push_map_physical_mem(uae_u64 regsin, uae_u64 regsout, comp_ppc_reg dest_mem_reg, comp_ppc_reg source_reg)
{
	//TODO: this temp registration allocation must be moved out from the macroblock
	comp_tmp_reg* tmpreg = comp_allocate_temp_register(NULL, PPC_TMP_REG_NOTUSED_MAPPED);

	comp_mb_init(mb,
				comp_macroblock_impl_map_physical_mem,
				regsin, regsout);
	mb->map_physical_mem.output_reg = dest_mem_reg;
	mb->map_physical_mem.input_reg = source_reg;
	mb->map_physical_mem.temp_reg = tmpreg->mapped_reg_num;

	comp_free_temp_register(tmpreg);
}

void comp_macroblock_impl_map_physical_mem(union comp_compiler_mb_union* mb)
{
	helper_map_physical_mem(
			mb->map_physical_mem.input_reg,
			mb->map_physical_mem.output_reg,
			mb->map_physical_mem.temp_reg);
}

/** Macroblock helper: implementation of the physical address mapping
 *  Parameters:
 *     inreg - source 68k address
 *     outreg - output register for the result (physical address)
 *     tmpreg - temporary register for the calculation
 *  Note: inreg and outreg can be the same, but the tmpreg must be an independent
 *  register which is trashed.
 *  PPCR_SPECTMP (R0) is used by this function, it cannot be specified as any of the parameter registers.
 */
STATIC_INLINE void helper_map_physical_mem(comp_ppc_reg inreg, comp_ppc_reg outreg, comp_ppc_reg tmpreg)
{
	//TODO: preload base address array start into a GPR
	//Load base address array address to tmp reg
	comp_ppc_liw(tmpreg, (uae_u32)baseaddr);

	//Get 64k page index into R0: R0 = (inreg >> 14) & 0x3fffc;
	comp_ppc_rlwinm(PPCR_SPECTMP_MAPPED, inreg, 18, 14, 29, FALSE);

	//Load base address for the memory block to temp reg: rtmp = rtmp[r0]
	comp_ppc_lwzx(tmpreg, tmpreg, PPCR_SPECTMP_MAPPED);

	//TODO: base and offset could be sent separately and used in instruction code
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
