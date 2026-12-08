/*
 * Copyright (C) 2014 Patrick Mours
 * SPDX-License-Identifier: BSD-3-Clause
 */

#pragma once

#include "effect_symbol_table.hpp"

namespace reshadefx
{
	/// <summary>
	/// A parser for the ReShade FX shader language.
	/// </summary>
	class parser : symbol_table
	{
	public:
		// Define constructor explicitly because lexer class is not included here
		parser();
		~parser();

		/// <summary>
		/// Enables GLSL code generation.
		/// </summary>
		/// <param name="vulkan_semantics">Generate GLSL for OpenGL or for Vulkan.</param>
		/// <param name="debug_info">Whether to append debug information like line directives to the generated code.</param>
		/// <param name="uniforms_to_spec_constants">Whether to convert uniform variables to specialization constants.</param>
		/// <param name="enable_16bit_types">Use real 16-bit types for the minimum precision types "min16int", "min16uint" and "min16float".</param>
		/// <param name="flip_vert_y">Insert code to flip the Y component of the output position in vertex shaders.</param>
		void set_codegen_glsl(bool vulkan_semantics, bool debug_info, bool uniforms_to_spec_constants, bool enable_16bit_types = false, bool flip_vert_y = false);
		/// <summary>
		/// Enables HLSL code generation.
		/// </summary>
		/// <param name="shader_model">The HLSL shader model version (e.g. 30, 41, 50, 60, ...)</param>
		/// <param name="debug_info">Whether to append debug information like line directives to the generated code.</param>
		/// <param name="uniforms_to_spec_constants">Whether to convert uniform variables to specialization constants.</param>
		void set_codegen_hlsl(unsigned int shader_model, bool debug_info, bool uniforms_to_spec_constants);
		void set_codegen_dxbc(unsigned int shader_model, bool debug_info, bool uniforms_to_spec_constants, int optimization_level);
		void set_codegen_dxil(unsigned int shader_model, bool debug_info, bool uniforms_to_spec_constants, int optimization_level);
		/// <summary>
		/// Enables SPIR-V code generation.
		/// </summary>
		/// <param name="vulkan_semantics">Generate SPIR-V for OpenGL or for Vulkan.</param>
		/// <param name="debug_info">Whether to append debug information like line directives to the generated code.</param>
		/// <param name="uniforms_to_spec_constants">Whether to convert uniform variables to specialization constants.</param>
		/// <param name="enable_16bit_types">Use real 16-bit types for the minimum precision types "min16int", "min16uint" and "min16float".</param>
		/// <param name="flip_vert_y">Insert code to flip the Y component of the output position in vertex shaders.</param>
		void set_codegen_spirv(bool vulkan_semantics, bool debug_info, bool uniforms_to_spec_constants, bool enable_16bit_types = false, bool flip_vert_y = false);

		/// <summary>
		/// Parses the provided source code and generate code for it.
		/// </summary>
		/// <param name="source">Source code string to parse.</param>
		/// <returns><see langword="true"/> if parsing was successfull, <see langword="false"/> otherwise.</returns>
		bool parse(std::string source);

		/// <summary>
		/// Gets the list of error messages.
		/// </summary>
		const std::string &errors() const { return _errors; }
		/// <summary>
		/// Gets the generated code.
		/// </summary>
		class codegen *output() const { return _codegen; }
		class codegen *output_release()
		{
			codegen *const result = _codegen;
			_codegen = nullptr;
			return result;
		}

	private:
		void error(const location &location, unsigned int code, const std::string &message);
		void warning(const location &location, unsigned int code, const std::string &message);

		void backup();
		void restore();

		bool peek(char tok) const { return _token_next.id == static_cast<tokenid>(tok); }
		bool peek(tokenid tokid) const { return _token_next.id == tokid; }
		void consume();
		void consume_until(char tok) { return consume_until(static_cast<tokenid>(tok)); }
		void consume_until(tokenid tokid);
		bool accept(char tok) { return accept(static_cast<tokenid>(tok)); }
		bool accept(tokenid tokid);
		bool expect(char tok) { return expect(static_cast<tokenid>(tok)); }
		bool expect(tokenid tokid);

		bool accept_symbol(std::string &identifier, scoped_symbol &symbol);
		bool accept_type_class(type &type);
		bool accept_type_qualifiers(type &type);
		bool accept_unary_op();
		bool accept_postfix_op();
		bool peek_multary_op(unsigned int &precedence) const;
		bool accept_assignment_op();

		bool parse_top(bool &parse_success);
		bool parse_struct();
		bool parse_function(type type, std::string name, shader_type stype, int num_threads[3]);
		bool parse_variable(type type, std::string name, bool global = false);
		bool parse_technique();
		bool parse_technique_pass(effect::pass &info);
		bool parse_type(type &type);
		bool parse_array_length(type &type);
		bool parse_expression(expression &expression);
		bool parse_expression_unary(expression &expression);
		bool parse_expression_multary(expression &expression, unsigned int precedence = 0);
		bool parse_expression_assignment(expression &expression);
		bool parse_initializer_list(expression &expression, type type);
		bool parse_annotations(std::vector<effect::annotation> &annotations);
		bool parse_statement(bool scoped);
		bool parse_statement_block(bool scoped);

		std::string _errors;

		class lexer *_lexer = nullptr;
		class codegen *_codegen = nullptr;

		token _token;
		token _token_next;
		token _token_backup;

		std::vector<uint32_t> _loop_break_target_stack;
		std::vector<uint32_t> _loop_continue_target_stack;
	};
}
