/*
 * Copyright (C) 2014 Patrick Mours
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include "effect_lexer.hpp"
#include "effect_preprocessor.hpp"
#include <limits>
#include <cstdio> // fclose, fopen, fread, fseek
#include <cassert>
#include <algorithm> // std::find_if

#ifndef _WIN32
	// On Linux systems the native path encoding is UTF-8 already, so no conversion necessary
	#define u8path(p) path(p)
	#define u8string() string()
#endif

enum op_type
{
	op_none = -1,

	op_or,
	op_and,
	op_bitor,
	op_bitxor,
	op_bitand,
	op_not_equal,
	op_equal,
	op_less,
	op_greater,
	op_less_equal,
	op_greater_equal,
	op_leftshift,
	op_rightshift,
	op_add,
	op_subtract,
	op_multiply,
	op_divide,
	op_modulo,
	op_plus,
	op_negate,
	op_not,
	op_bitnot,
	op_parentheses
};

enum macro_replacement
{
	macro_replacement_start = '\x00',
	macro_replacement_argument = '\xFD',
	macro_replacement_concat = '\xFF',
	macro_replacement_stringize = '\xFE',
};

static const int s_precedence_lookup[] = {
	2, 3, 4, 5, 6, // bitwise operators
	7, 7, 8, 8, 8, 8, // logical operators
	9, 9, // left shift, right shift
	10, 10, // add, subtract
	11, 11, 11, // multiply, divide, modulo
	12, 12, 12, 12 // unary operators
};

static bool read_file(const std::filesystem::path &path, std::string &file_data)
{
	// Read file contents into memory
#ifndef _WIN32
	FILE *const file = fopen(path.c_str(), "rb");
#else
	FILE *const file = _wfsopen(path.c_str(), L"rb", SH_DENYWR);
#endif
	if (file == nullptr)
		return false;

	fseek(file, 0, SEEK_END);
	const size_t file_size = ftell(file);
	fseek(file, 0, SEEK_SET);

	file_data.resize(file_size + 1, '\0'); // One additional character at the end for new line feed set below
	const size_t file_size_read = fread(file_data.data(), 1, file_size, file);

	// No longer need to have a handle open to the file, since all data was read, so can safely close it
	fclose(file);

	if (file_size_read != file_size)
		return false;

	// Append a new line feed to the end of the input string to avoid issues with parsing
	file_data.back() = '\n';

	// Remove UTF-8 BOM (0xEFBBBF is the UTF-8 byte sequence for the character 0xFEFF)
	if (file_data.size() >= 3 &&
		static_cast<unsigned char>(file_data[0]) == 0xEF &&
		static_cast<unsigned char>(file_data[1]) == 0xBB &&
		static_cast<unsigned char>(file_data[2]) == 0xBF)
		file_data.erase(0, 3);

	return true;
}

static std::string escape_string(std::string s, const char *escape_chars = "\\\"")
{
	for (size_t offset = 0; (offset = s.find_first_of(escape_chars, offset)) != std::string::npos; offset += 2)
		s.insert(offset, 1, '\\');
	return '\"' + s + '\"';
}

reshadefx::preprocessor::preprocessor()
{
}
reshadefx::preprocessor::~preprocessor()
{
}

void reshadefx::preprocessor::add_include_path(const std::filesystem::path &path)
{
	assert(!path.empty());
	_include_paths.push_back(path);
}
bool reshadefx::preprocessor::add_macro_definition(const std::string &name, const macro &definition)
{
	assert(!name.empty());
	const auto insert = _macros.emplace(name, definition);
	if (insert.second)
		return true;
	// Allow redefinition of identical macros
	const macro &existing_definition = insert.first->second;
	return
		existing_definition.replacement_list == definition.replacement_list &&
		existing_definition.parameters == definition.parameters &&
		existing_definition.is_predefined == definition.is_predefined &&
		existing_definition.is_variadic == definition.is_variadic &&
		existing_definition.is_function_like == definition.is_function_like;
}

bool reshadefx::preprocessor::append_file(const std::filesystem::path &path)
{
	std::string source_code;
	if (!read_file(path, source_code))
		return false;

	return append_string(std::move(source_code), path);
}
bool reshadefx::preprocessor::append_string(std::string source_code, const std::filesystem::path &path)
{
	// Enforce all input strings to end with a line feed
	if (source_code.empty() || source_code.back() != '\n')
		return false;

	// Only consider new errors added below for the success of this call
	const size_t errors_offset = _errors.length();

	// Give this push a name, so that lexer location starts at a new line
	// This is necessary in case this string starts with a preprocessor directive, since the lexer only reports those as such if they appear at the beginning of a new line
	// But without a name, the lexer location is set to the last token location, which most likely will not be at the start of the line
	push(std::move(source_code), path.empty() ? "unknown" : path.u8string());
	parse();

	return _errors.find(": preprocessor error: ", errors_offset) == std::string::npos;
}

std::vector<std::filesystem::path> reshadefx::preprocessor::included_files() const
{
	std::vector<std::filesystem::path> files;
	files.reserve(_file_cache.size());
	for (const std::pair<std::string, std::string> &cache_entry : _file_cache)
		files.push_back(std::filesystem::u8path(cache_entry.first));
	return files;
}
std::vector<std::pair<std::string, std::string>> reshadefx::preprocessor::used_macro_definitions() const
{
	std::vector<std::pair<std::string, std::string>> definitions;
	definitions.reserve(_used_macros.size());
	for (const std::string &name : _used_macros)
	{
		const auto macro_it = _macros.find(name);
		// Do not include function-like macros, since they are more likely to contain a complex replacement list
		if (macro_it != _macros.end() && !macro_it->second.is_function_like)
			definitions.emplace_back(name, macro_it->second.replacement_list);
	}
	return definitions;
}

void reshadefx::preprocessor::error(const location &location, const std::string &message)
{
	_errors += location.source;
	_errors += '(' + std::to_string(location.line) + ", " + std::to_string(location.column) + ')';
	_errors += ": preprocessor error: ";
	_errors += message;
	_errors += '\n';
}
void reshadefx::preprocessor::warning(const location &location, const std::string &message)
{
	_errors += location.source;
	_errors += '(' + std::to_string(location.line) + ", " + std::to_string(location.column) + ')';
	_errors += ": preprocessor warning: ";
	_errors += message;
	_errors += '\n';
}

void reshadefx::preprocessor::push(std::string input, const std::string &name)
{
	location start_location = !name.empty() ?
		// Start at the beginning of the file when pushing a new file
		location(name, 1) :
		// Start with last known token location when pushing an unnamed string
		_token.location;

	input_level level = { name };
	level.lexer.reset(new lexer(
		std::move(input),
		true  /* ignore_comments */,
		false /* ignore_whitespace */,
		false /* ignore_pp_directives */,
		false /* ignore_line_directives */,
		true  /* ignore_keywords */,
		false /* escape_string_literals */,
		start_location));
	level.next_token.id = tokenid::unknown;
	level.next_token.location = start_location; // This is used in 'consume' to initialize the output location

	// Inherit hidden macros from parent
	if (!_input_stack.empty())
		level.hidden_macros = _input_stack.back().hidden_macros;

	_input_stack.push_back(std::move(level));
	_next_input_index = _input_stack.size() - 1;

	// Advance into the input stack to update next token
	consume();
}

bool reshadefx::preprocessor::peek(tokenid tokid) const
{
	if (_input_stack.empty())
		return tokid == tokenid::end_of_file;

	return _input_stack[_next_input_index].next_token == tokid;
}
void reshadefx::preprocessor::consume()
{
	_current_input_index = _next_input_index;

	if (_input_stack.empty())
	{
		// End of input has been reached already (this can happen when the input text is not terminated with a new line)
		assert(_current_input_index == 0);
		return;
	}

	// Clear out input stack, now that the current token is overwritten
	while (_input_stack.size() > (_current_input_index + 1))
		_input_stack.pop_back();

	// Update location information after switching input levels
	input_level &input = _input_stack[_current_input_index];
	if (!input.name.empty() && input.name != _output_location.source)
	{
		_output += "#line " + std::to_string(input.next_token.location.line) + " \"" + input.name + "\"\n";
		// Line number is increased before checking against next token in 'tokenid::end_of_line' handling in 'parse' function below, so compensate for that here
		_output_location.line = input.next_token.location.line - 1;
		_output_location.source = input.name;
	}

	// Set current token
	_token = std::move(input.next_token);
	_current_token_raw_data = input.lexer->input_string().substr(_token.offset, _token.length);
	// Comments are turned into whitespace by the lexer, but keep their text, so replace that with a single space
	if (_token == tokenid::space && _current_token_raw_data[0] == '/')
		_current_token_raw_data = ' ';

	// Get the next token
	input.next_token = input.lexer->lex();

	// Verify string literals (since the lexer cannot throw errors itself)
	if (_token == tokenid::string_literal && _current_token_raw_data.back() != '\"')
		error(_token.location, "unterminated string literal");

	// Pop input level if lexical analysis has reached the end of it
	// This ensures the EOF token is not consumed until the very last file
	while (peek(tokenid::end_of_file))
	{
		// Remove any unterminated blocks from the stack
		for (; !_if_stack.empty() && _if_stack.back().input_index >= _next_input_index; _if_stack.pop_back())
			error(_if_stack.back().pp_token.location, "unterminated #if");

		if (_next_input_index == 0)
		{
			// End of input has been reached, so cannot pop further and this is the last token
			_input_stack.pop_back();
			return;
		}
		else
		{
			_next_input_index -= 1;
		}
	}
}
void reshadefx::preprocessor::consume_until(tokenid tokid)
{
	while (!accept(tokid) && !peek(tokenid::end_of_file))
	{
		consume();
	}
}

bool reshadefx::preprocessor::accept(tokenid tokid, bool ignore_whitespace)
{
	if (ignore_whitespace && peek(tokenid::space))
	{
		token prev_token = _token;
		std::string prev_token_raw_data = _current_token_raw_data;

		while (peek(tokenid::space))
		{
			consume();
			prev_token_raw_data += _current_token_raw_data;
		}

		// Restore the previous token if the expected token does not follow the whitespace (but keep the consumed whitespace with it, so that it is still part of the output)
		if (tokid != tokenid::space && !peek(tokid))
		{
			_token = std::move(prev_token);
			_current_token_raw_data = std::move(prev_token_raw_data);
			return false;
		}
	}

	if (peek(tokid))
	{
		consume();
		return true;
	}

	return false;
}
bool reshadefx::preprocessor::expect(tokenid tokid)
{
	if (!accept(tokid))
	{
		if (_input_stack.empty())
			return tokid == tokenid::end_of_line || tokid == tokenid::end_of_file;

		token actual_token = _input_stack[_next_input_index].next_token;
		actual_token.location.source = _output_location.source;

		if (actual_token == tokenid::end_of_line)
		{
			error(actual_token.location, "syntax error: unexpected new line");
		}
		else
		{
			const std::string token_string = _input_stack[_next_input_index].lexer->input_string().substr(actual_token.offset, actual_token.length);
			error(actual_token.location, "syntax error: unexpected token '" + token_string + '\'');
		}

		return false;
	}

	return true;
}

void reshadefx::preprocessor::parse()
{
	std::string line;
	uint32_t line_start = 0;

	// Consume all tokens in the input
	while (!peek(tokenid::end_of_file))
	{
		consume();

		_recursion_count = 0;

		const bool skip = !_if_stack.empty() && _if_stack.back().skipping;

		// Ignore token if the current section is disabled, except for conditional directives, which need to be processed to keep track of nesting
		if (skip && (_token < tokenid::hash_if || _token > tokenid::hash_endif))
			continue;

		// Keep track of the line the current output line starts on, since it may end on a later one (e.g. when a macro invocation spans multiple lines)
		if (line.empty())
			line_start = _token.location.line;

		bool success = true;

		switch (_token)
		{
		case tokenid::hash_if:
			success = parse_if();
			break;
		case tokenid::hash_ifdef:
			success = parse_ifdef();
			break;
		case tokenid::hash_ifndef:
			success = parse_ifndef();
			break;
		case tokenid::hash_else:
			success = parse_else();
			break;
		case tokenid::hash_elif:
			success = parse_elif();
			break;
		case tokenid::hash_endif:
			success = parse_endif();
			break;

		case tokenid::hash_def:
			success = parse_def();
			break;
		case tokenid::hash_undef:
			success = parse_undef();
			break;
		case tokenid::hash_error:
			success = parse_error();
			break;
		case tokenid::hash_warning:
			success = parse_warning();
			break;
		case tokenid::hash_pragma:
			success = parse_pragma();
			break;

		case tokenid::hash_include:
			parse_include();
			continue;

		case tokenid::hash_unknown:
			// Standalone "#" is valid and should be ignored
			if (_token.length != 0)
				error(_token.location, "unrecognized preprocessing directive '" + _token.literal_as_string + '\'');
			break;

		case tokenid::end_of_line:
			if (line.empty())
				continue; // Do not append empty lines to output, instead emit "#line" statements
			_output_location.line++;
			if (line_start != _output_location.line)
			{
				_output += "#line " + std::to_string(line_start) + '\n';
				_output_location.line = line_start;
			}
			_output += line;
			_output += '\n';
			line.clear();
			continue;
		case tokenid::identifier:
			if (evaluate_identifier_as_macro())
				continue;
			[[fallthrough]];
		default:
			line += _current_token_raw_data;
			continue;
		}

		// Directives have to end at the end of the line (rest of the line is ignored when a directive failed to parse or in a disabled section)
		if (!skip && (!success || !expect(tokenid::end_of_line)))
			consume_until(tokenid::end_of_line);
	}

	// Append the last line after the EOF token was reached to the output
	_output += line;
	_output += '\n';
}

bool reshadefx::preprocessor::parse_def()
{
	if (!expect(tokenid::identifier))
		return false;

	if (_token.literal_as_string == "defined")
	{
		warning(_token.location, "macro name 'defined' is reserved");
		return true;
	}

	const location location = std::move(_token.location);
	std::pair<std::string, macro> definition = { std::move(_token.literal_as_string), macro() };

	// Only create function-like macro if the parenthesis follows the macro name without any whitespace between
	if (accept(tokenid::parenthesis_open, false))
	{
		definition.second.is_function_like = true;

		while (accept(tokenid::identifier))
		{
			definition.second.parameters.push_back(_token.literal_as_string);

			if (!accept(tokenid::comma))
				break;
		}

		if (accept(tokenid::ellipsis))
			definition.second.is_variadic = true;

		if (!expect(tokenid::parenthesis_close))
			return false;
	}

	const bool success = create_macro_replacement_list(definition.second);

	if (!add_macro_definition(definition.first, definition.second))
	{
		error(location, "redefinition of '" + definition.first + "'");
	}

	return success;
}
bool reshadefx::preprocessor::parse_undef()
{
	if (!expect(tokenid::identifier))
		return false;

	if (_token.literal_as_string == "defined")
	{
		warning(_token.location, "macro name 'defined' is reserved");
		return true;
	}

	_macros.erase(_token.literal_as_string);

	return true;
}

bool reshadefx::preprocessor::parse_if()
{
	if_level level;
	level.pp_token = _token;
	level.input_index = _current_input_index;

	const bool parent_skipping = !_if_stack.empty() && _if_stack.back().skipping;
	if (parent_skipping)
	{
		level.value = false;
		level.skipping = true;
	}
	else
	{
		// Evaluate expression after updating 'pp_token', so that it points at the beginning # token
		level.value = evaluate_expression();
		level.skipping = !level.value;

		// Ignore rest of the line in case expression evaluation failed (but leave the end of line token)
		while (!peek(tokenid::end_of_line) && !peek(tokenid::end_of_file))
			consume();
	}

	_if_stack.push_back(std::move(level));

	return true;
}
bool reshadefx::preprocessor::parse_ifdef()
{
	if_level level;
	level.pp_token = _token;
	level.input_index = _current_input_index;

	const bool parent_skipping = !_if_stack.empty() && _if_stack.back().skipping;
	if (parent_skipping)
	{
		level.value = false;
		level.skipping = true;
	}
	else
	{
		if (!expect(tokenid::identifier))
			return false;

		level.value = is_defined(_token.literal_as_string);
		level.skipping = !level.value;

		// Only add to used macro list if this #ifdef is active and the macro was not defined before
		if (const auto macro_it = _macros.find(_token.literal_as_string);
			macro_it == _macros.end() || macro_it->second.is_predefined)
			_used_macros.emplace(_token.literal_as_string);
	}

	_if_stack.push_back(std::move(level));

	return true;
}
bool reshadefx::preprocessor::parse_ifndef()
{
	if_level level;
	level.pp_token = _token;
	level.input_index = _current_input_index;

	const bool parent_skipping = !_if_stack.empty() && _if_stack.back().skipping;
	if (parent_skipping)
	{
		level.value = false;
		level.skipping = true;
	}
	else
	{
		if (!expect(tokenid::identifier))
			return false;

		level.value = !is_defined(_token.literal_as_string);
		level.skipping = !level.value;

		// Only add to used macro list if this #ifndef is active and the macro was not defined before
		if (const auto macro_it = _macros.find(_token.literal_as_string);
			macro_it == _macros.end() || macro_it->second.is_predefined)
			_used_macros.emplace(_token.literal_as_string);
	}

	_if_stack.push_back(std::move(level));

	return true;
}
bool reshadefx::preprocessor::parse_elif()
{
	if (_if_stack.empty())
	{
		error(_token.location, "missing #if for #elif");
		return false;
	}

	if_level &level = _if_stack.back();
	if (level.pp_token == tokenid::hash_else)
	{
		error(_token.location, "#elif is not allowed after #else");
		return false;
	}

	// Update 'pp_token' before evaluating expression, so that it points at the beginning # token
	level.pp_token = _token;
	level.input_index = _current_input_index;

	const bool parent_skipping = _if_stack.size() > 1 && _if_stack[_if_stack.size() - 2].skipping;
	if (parent_skipping)
	{
		level.value = false;
		level.skipping = true;
	}
	else
	{
		const bool condition_result = evaluate_expression();
		level.skipping = level.value || !condition_result;

		if (!level.value)
			level.value = condition_result;

		// Ignore rest of the line in case expression evaluation failed (but leave the end of line token)
		while (!peek(tokenid::end_of_line) && !peek(tokenid::end_of_file))
			consume();
	}

	return true;
}
bool reshadefx::preprocessor::parse_else()
{
	if (_if_stack.empty())
	{
		error(_token.location, "missing #if for #else");
		return false;
	}

	if_level &level = _if_stack.back();
	if (level.pp_token == tokenid::hash_else)
	{
		error(_token.location, "#else is not allowed after #else");
		return false;
	}

	level.pp_token = _token;
	level.input_index = _current_input_index;

	const bool parent_skipping = _if_stack.size() > 1 && _if_stack[_if_stack.size() - 2].skipping;
	if (parent_skipping)
	{
		level.value = false;
		level.skipping = true;
	}
	else
	{
		level.skipping = parent_skipping || level.value;

		if (!level.value)
			level.value = true;
	}

	return true;
}
bool reshadefx::preprocessor::parse_endif()
{
	if (_if_stack.empty())
	{
		error(_token.location, "missing #if for #endif");
		return false;
	}

	_if_stack.pop_back();

	return true;
}

bool reshadefx::preprocessor::parse_error()
{
	const location keyword_location = std::move(_token.location);

	if (!expect(tokenid::string_literal))
		return false;

	error(keyword_location, _token.literal_as_string);

	return true;
}
bool reshadefx::preprocessor::parse_warning()
{
	const location keyword_location = std::move(_token.location);

	if (!expect(tokenid::string_literal))
		return false;

	warning(keyword_location, _token.literal_as_string);

	return true;
}

bool reshadefx::preprocessor::parse_pragma()
{
	const location keyword_location = std::move(_token.location);

	if (!expect(tokenid::identifier))
		return false;

	std::string pragma = std::move(_token.literal_as_string);

	while (!peek(tokenid::end_of_line) && !peek(tokenid::end_of_file))
	{
		consume();

		if (_token == tokenid::identifier && evaluate_identifier_as_macro())
			continue;

		// Collapse all whitespace down to a single space
		if (_token != tokenid::space)
			pragma += _current_token_raw_data;
		else if (pragma.back() != ' ')
			pragma += ' ';
	}

	// Trim whitespace following the pragma (e.g. before a comment)
	if (pragma.back() == ' ')
		pragma.pop_back();

	if (pragma == "once")
	{
		// Clear file contents, so that future include statements simply push an empty string instead of these file contents again
		if (const auto file_it = _file_cache.find(_output_location.source);
			file_it != _file_cache.end())
		{
			file_it->second.clear();
		}
		return true;
	}

	// Convert preprocessor pragma directive to pragma operator
	_output += "_Pragma(" + escape_string(pragma) + ")\n";

	return true;
}

void reshadefx::preprocessor::parse_include()
{
	const location keyword_location = std::move(_token.location);

	while (accept(tokenid::identifier))
	{
		if (!evaluate_identifier_as_macro())
		{
			error(_token.location, "syntax error: unexpected identifier in #include");
			consume_until(tokenid::end_of_line);
			return;
		}
	}

	if (!expect(tokenid::string_literal))
	{
		consume_until(tokenid::end_of_line);
		return;
	}

	std::filesystem::path file_name = std::filesystem::u8path(_token.literal_as_string);
	std::filesystem::path file_path = std::filesystem::u8path(_output_location.source);
	file_path.replace_filename(file_name);

	std::error_code ec;
	if (!std::filesystem::exists(file_path, ec))
		for (const std::filesystem::path &include_path : _include_paths)
			if (std::filesystem::exists(file_path = include_path / file_name, ec))
				break;

	// Normalize path, so that the same file is identified by the same name regardless of how it was found (e.g. for "#pragma once" and the recursion check below)
	file_path = file_path.lexically_normal();

	const std::string file_path_string = file_path.u8string();

	// Detect recursive include and abort to avoid infinite loop
	if (std::find_if(_input_stack.begin(), _input_stack.end(),
			[&file_path_string](const input_level &level) {
				return level.name == file_path_string;
			}) != _input_stack.end())
		return error(_token.location, "recursive #include");

	std::string input;

	if (const auto file_it = _file_cache.find(file_path_string);
		file_it != _file_cache.end())
	{
		input = file_it->second;
	}
	else
	{
		if (!read_file(file_path, input))
			return error(keyword_location, "could not open included file '" + file_name.u8string() + '\'');

		_file_cache.emplace(file_path_string, input);
	}

	// Skip end of line character following the include statement before pushing, so that the line number is already pointing to the next line when popping out of it again
	if (!expect(tokenid::end_of_line))
		consume_until(tokenid::end_of_line);

	// Clear out input stack before pushing include, so that hidden macros do not bleed into the include
	while (_input_stack.size() > (_next_input_index + 1))
		_input_stack.pop_back();

	push(std::move(input), file_path_string);
}

bool reshadefx::preprocessor::evaluate_expression()
{
	struct rpn_token
	{
		int value;
		bool is_op;
	};

	size_t rpn_index = 0;
	size_t stack_index = 0;
	constexpr size_t STACK_SIZE = 128;
	rpn_token rpn[STACK_SIZE];
	int stack[STACK_SIZE];

	// Keep track of previous token to figure out data type of expression
	tokenid previous_token = _token;

	// Run shunting-yard algorithm
	while (!peek(tokenid::end_of_line) && !peek(tokenid::end_of_file))
	{
		if (stack_index >= STACK_SIZE || rpn_index >= STACK_SIZE)
		{
			error(_token.location, "expression evaluator ran out of stack space");
			return false;
		}

		consume();

		auto op = op_none;
		bool left_associative = true;
		bool parenthesis_matched = false;

		switch (_token)
		{
		case tokenid::space:
			continue;
		case tokenid::exclaim:
			op = op_not;
			left_associative = false;
			break;
		case tokenid::percent:
			op = op_modulo;
			break;
		case tokenid::ampersand:
			op = op_bitand;
			break;
		case tokenid::star:
			op = op_multiply;
			break;
		case tokenid::plus:
			left_associative =
				previous_token == tokenid::int_literal ||
				previous_token == tokenid::uint_literal ||
				previous_token == tokenid::identifier ||
				previous_token == tokenid::parenthesis_close;
			op = left_associative ? op_add : op_plus;
			break;
		case tokenid::minus:
			left_associative =
				previous_token == tokenid::int_literal ||
				previous_token == tokenid::uint_literal ||
				previous_token == tokenid::identifier ||
				previous_token == tokenid::parenthesis_close;
			op = left_associative ? op_subtract : op_negate;
			break;
		case tokenid::slash:
			op = op_divide;
			break;
		case tokenid::less:
			op = op_less;
			break;
		case tokenid::greater:
			op = op_greater;
			break;
		case tokenid::caret:
			op = op_bitxor;
			break;
		case tokenid::pipe:
			op = op_bitor;
			break;
		case tokenid::tilde:
			op = op_bitnot;
			left_associative = false;
			break;
		case tokenid::exclaim_equal:
			op = op_not_equal;
			break;
		case tokenid::ampersand_ampersand:
			op = op_and;
			break;
		case tokenid::less_less:
			op = op_leftshift;
			break;
		case tokenid::less_equal:
			op = op_less_equal;
			break;
		case tokenid::equal_equal:
			op = op_equal;
			break;
		case tokenid::greater_greater:
			op = op_rightshift;
			break;
		case tokenid::greater_equal:
			op = op_greater_equal;
			break;
		case tokenid::pipe_pipe:
			op = op_or;
			break;
		default:
			// This is not an operator token
			break;
		}

		switch (_token)
		{
		case tokenid::parenthesis_open:
			stack[stack_index++] = op_parentheses;
			break;
		case tokenid::parenthesis_close:
			parenthesis_matched = false;
			while (stack_index > 0)
			{
				const int op2 = stack[--stack_index];
				if (op2 == op_parentheses)
				{
					parenthesis_matched = true;
					break;
				}

				if (rpn_index >= STACK_SIZE)
				{
					error(_token.location, "expression evaluator ran out of stack space");
					return false;
				}

				rpn[rpn_index++] = { op2, true };
			}

			if (!parenthesis_matched)
			{
				error(_token.location, "unmatched ')'");
				return false;
			}
			break;
		case tokenid::identifier:
			if (evaluate_identifier_as_macro())
				continue;

			if (_token.literal_as_string == "exists")
			{
				const bool has_parentheses = accept(tokenid::parenthesis_open);

				while (accept(tokenid::identifier))
				{
					if (!evaluate_identifier_as_macro())
					{
						error(_token.location, "syntax error: unexpected identifier after 'exists'");
						return false;
					}
				}

				if (!expect(tokenid::string_literal))
					return false;

				std::filesystem::path file_name = std::filesystem::u8path(_token.literal_as_string);
				std::filesystem::path file_path = std::filesystem::u8path(_output_location.source);
				file_path.replace_filename(file_name);

				if (has_parentheses && !expect(tokenid::parenthesis_close))
					return false;

				std::error_code ec;
				if (!std::filesystem::exists(file_path, ec))
					for (const std::filesystem::path &include_path : _include_paths)
						if (std::filesystem::exists(file_path = include_path / file_name, ec))
							break;

				rpn[rpn_index++] = { std::filesystem::exists(file_path, ec) ? 1 : 0, false };
				// This evaluates to a value, so a following '+' or '-' is a binary operator
				previous_token = tokenid::int_literal;
				continue;
			}
			if (_token.literal_as_string == "defined")
			{
				const bool has_parentheses = accept(tokenid::parenthesis_open);

				if (!expect(tokenid::identifier))
					return false;

				const std::string macro_name = std::move(_token.literal_as_string);

				if (has_parentheses && !expect(tokenid::parenthesis_close))
					return false;

				rpn[rpn_index++] = { is_defined(macro_name) ? 1 : 0, false };
				// This evaluates to a value, so a following '+' or '-' is a binary operator
				previous_token = tokenid::int_literal;
				continue;
			}

			// An identifier that cannot be replaced with a number becomes zero
			rpn[rpn_index++] = { 0, false };
			break;
		case tokenid::int_literal:
		case tokenid::uint_literal:
			rpn[rpn_index++] = { _token.literal_as_int, false };
			break;
		default:
			if (op == op_none)
			{
				error(_token.location, "invalid expression");
				return false;
			}

			while (stack_index > 0)
			{
				const int prev_op = stack[stack_index - 1];
				if (prev_op == op_parentheses || rpn_index >= STACK_SIZE)
					break;

				if (left_associative ?
					(s_precedence_lookup[op] > s_precedence_lookup[prev_op]) :
					(s_precedence_lookup[op] >= s_precedence_lookup[prev_op]))
					break;

				stack_index--;
				rpn[rpn_index++] = { prev_op, true };
			}

			stack[stack_index++] = op;
			break;
		}

		previous_token = _token;
	}

	while (stack_index > 0)
	{
		const int op = stack[--stack_index];
		if (op == op_parentheses)
		{
			error(_token.location, "unmatched '('");
			return false;
		}

		if (rpn_index >= STACK_SIZE)
		{
			error(_token.location, "expression evaluator ran out of stack space");
			return false;
		}

		rpn[rpn_index++] = { op, true };
	}

#define IMPLEMENT_PP_UNARY_OPERATION(op) { \
	if (stack_index < 1) \
	{ \
		error(_token.location, "invalid expression"); \
		return false; \
	} \
	stack[stack_index - 1] = op stack[stack_index - 1]; \
	}
#define IMPLEMENT_PP_BINARY_OPERATION(op) { \
	if (stack_index < 2) \
	{ \
		error(_token.location, "invalid expression"); \
		return false; \
	} \
	stack[stack_index - 2] = stack[stack_index - 2] op stack[stack_index - 1]; \
	stack_index--; \
	}

	// Evaluate reverse polish notation output
	for (rpn_token *token = rpn; rpn_index--; token++)
	{
		if (!token->is_op)
		{
			stack[stack_index++] = token->value;
			continue;
		}

		switch (token->value)
		{
		case op_or:
			IMPLEMENT_PP_BINARY_OPERATION(||);
			break;
		case op_and:
			IMPLEMENT_PP_BINARY_OPERATION(&&);
			break;
		case op_bitor:
			IMPLEMENT_PP_BINARY_OPERATION(|);
			break;
		case op_bitxor:
			IMPLEMENT_PP_BINARY_OPERATION(^);
			break;
		case op_bitand:
			IMPLEMENT_PP_BINARY_OPERATION(&);
			break;
		case op_not_equal:
			IMPLEMENT_PP_BINARY_OPERATION(!=);
			break;
		case op_equal:
			IMPLEMENT_PP_BINARY_OPERATION(==);
			break;
		case op_less:
			IMPLEMENT_PP_BINARY_OPERATION(<);
			break;
		case op_greater:
			IMPLEMENT_PP_BINARY_OPERATION(>);
			break;
		case op_less_equal:
			IMPLEMENT_PP_BINARY_OPERATION(<=);
			break;
		case op_greater_equal:
			IMPLEMENT_PP_BINARY_OPERATION(>=);
			break;
		case op_leftshift:
			IMPLEMENT_PP_BINARY_OPERATION(<<);
			break;
		case op_rightshift:
			IMPLEMENT_PP_BINARY_OPERATION(>>);
			break;
		case op_add:
			IMPLEMENT_PP_BINARY_OPERATION(+);
			break;
		case op_subtract:
			IMPLEMENT_PP_BINARY_OPERATION(-);
			break;
		case op_multiply:
			IMPLEMENT_PP_BINARY_OPERATION(*);
			break;
		case op_divide:
			if (stack_index >= 2 && stack[stack_index - 1] == 0)
			{
				error(_token.location, "division by zero");
				return false;
			}
			// Division by -1 is a negation, handle that separately to avoid the integer overflow exception for INT_MIN / -1
			if (stack_index >= 2 && stack[stack_index - 1] == -1)
			{
				stack_index--;
				IMPLEMENT_PP_UNARY_OPERATION(-);
				break;
			}
			IMPLEMENT_PP_BINARY_OPERATION(/);
			break;
		case op_modulo:
			if (stack_index >= 2 && stack[stack_index - 1] == 0)
			{
				error(_token.location, "right operand of '%' is zero");
				return false;
			}
			// Remainder of a division by -1 is always zero, handle that separately to avoid the integer overflow exception for INT_MIN % -1
			if (stack_index >= 2 && stack[stack_index - 1] == -1)
			{
				stack_index--;
				stack[stack_index - 1] = 0;
				break;
			}
			IMPLEMENT_PP_BINARY_OPERATION(%);
			break;
		case op_plus:
			IMPLEMENT_PP_UNARY_OPERATION(+);
			break;
		case op_negate:
			IMPLEMENT_PP_UNARY_OPERATION(-);
			break;
		case op_not:
			IMPLEMENT_PP_UNARY_OPERATION(!);
			break;
		case op_bitnot:
			IMPLEMENT_PP_UNARY_OPERATION(~);
			break;
		}
	}

#undef IMPLEMENT_PP_UNARY_OPERATION
#undef IMPLEMENT_PP_BINARY_OPERATION

	if (stack_index != 1)
	{
		error(_token.location, "invalid expression");
		return false;
	}

	return stack[0] != 0;
}

bool reshadefx::preprocessor::evaluate_identifier_as_macro()
{
	if (_token.literal_as_string == "__LINE__")
	{
		push(std::to_string(_token.location.line));
		return true;
	}
	if (_token.literal_as_string == "__FILE__")
	{
		push(escape_string(_token.location.source));
		return true;
	}
	if (_token.literal_as_string == "__FILE_STEM__")
	{
		const std::filesystem::path file_stem = std::filesystem::u8path(_token.location.source).stem();
		push(escape_string(file_stem.u8string()));
		return true;
	}
	if (_token.literal_as_string == "__FILE_STEM_HASH__")
	{
		const std::filesystem::path file_stem = std::filesystem::u8path(_token.location.source).stem();
		push(std::to_string(std::hash<std::string>()(file_stem.u8string()) & 0xFFFFFFFF));
		return true;
	}
	if (_token.literal_as_string == "__FILE_NAME__")
	{
		const std::filesystem::path file_name = std::filesystem::u8path(_token.location.source).filename();
		push(escape_string(file_name.u8string()));
		return true;
	}
	if (_token.literal_as_string == "__FILE_NAME_HASH__")
	{
		const std::filesystem::path file_name = std::filesystem::u8path(_token.location.source).filename();
		push(std::to_string(std::hash<std::string>()(file_name.u8string()) & 0xFFFFFFFF));
		return true;
	}

	const auto macro_it = _macros.find(_token.literal_as_string);
	if (macro_it == _macros.end())
		return false;

	if (!_input_stack.empty())
	{
		const std::unordered_set<std::string> &hidden_macros = _input_stack[_current_input_index].hidden_macros;
		if (hidden_macros.find(_token.literal_as_string) != hidden_macros.end())
			return false;
	}

	const location macro_location = _token.location;
	if (_recursion_count++ >= 256)
	{
		error(macro_location, "macro recursion too high");
		return false;
	}

	std::vector<std::string> arguments;
	if (macro_it->second.is_function_like)
	{
		if (!accept(tokenid::parenthesis_open))
			return false; // Function like macro used without arguments, handle that like a normal identifier instead

		while (true)
		{
			int parentheses_level = 0;
			std::string argument;

			// Ignore whitespace preceding the argument
			accept(tokenid::space);

			if (accept(tokenid::parenthesis_close))
			{
				// An argument is empty if there is nothing between the parentheses or after the last comma
				if (!macro_it->second.parameters.empty())
					arguments.emplace_back();
				break;
			}

			while (true)
			{
				if (peek(tokenid::end_of_file))
				{
					error(macro_location, "unexpected end of file in macro expansion");
					return false;
				}

				// Consume all tokens of the argument
				consume();

				if (_token == tokenid::comma && parentheses_level == 0 && !(macro_it->second.is_variadic && arguments.size() == macro_it->second.parameters.size()))
					break; // Comma marks end of an argument (unless this is the last argument in a variadic macro invocation)
				if (_token == tokenid::parenthesis_open)
					parentheses_level++;
				if (_token == tokenid::parenthesis_close && --parentheses_level < 0)
					break;

				// Collapse all whitespace (including line breaks in arguments spanning multiple lines) down to a single space
				if (_token != tokenid::space && _token != tokenid::end_of_line)
					argument += _current_token_raw_data;
				else if (!argument.empty() && argument.back() != ' ')
					argument += ' ';
			}

			// Trim whitespace following the argument
			if (argument.size() && argument.back() == ' ')
				argument.pop_back();

			arguments.push_back(std::move(argument));

			if (parentheses_level < 0)
				break;
		}
	}

	expand_macro(macro_it->first, macro_it->second, arguments);

	return true;
}

bool reshadefx::preprocessor::is_defined(const std::string &name) const
{
	return _macros.find(name) != _macros.end() ||
		// Check built-in macros as well
		name == "__LINE__" ||
		name == "__FILE__" ||
		name == "__FILE_STEM__" ||
		name == "__FILE_STEM_HASH__" ||
		name == "__FILE_NAME__" ||
		name == "__FILE_NAME_HASH__";
}

void reshadefx::preprocessor::expand_macro(const std::string &name, const macro &definition, const std::vector<std::string> &arguments)
{
	if (definition.replacement_list.empty())
		return;

	// Verify argument count for function-like macros
	if (arguments.size() < definition.parameters.size())
		return warning(_token.location, "not enough arguments for function-like macro invocation '" + name + "'");
	if (arguments.size() > definition.parameters.size() && !definition.is_variadic)
		return warning(_token.location, "too many arguments for function-like macro invocation '" + name + "'");

	std::string input;
	input.reserve(definition.replacement_list.size());

	for (size_t offset = 0; offset < definition.replacement_list.size(); ++offset)
	{
		if (definition.replacement_list[offset] != macro_replacement_start)
		{
			input += definition.replacement_list[offset];
			continue;
		}

		// This is a special replacement sequence
		const char type = definition.replacement_list[++offset];
		const char index = definition.replacement_list[++offset];
		if (static_cast<size_t>(index) >= arguments.size())
		{
			if (definition.is_variadic)
			{
				// The concatenation operator has a special meaning when placed between a comma and a variable argument, deleting the preceding comma
				if (type == macro_replacement_concat && !input.empty() && input.back() == ',')
					input.pop_back();
				if (type == macro_replacement_stringize)
					input += "\"\"";
			}
			continue;
		}

		switch (type)
		{
		case macro_replacement_argument:
			// Argument prescan
			push(arguments[index] + static_cast<char>(macro_replacement_argument));
			while (true)
			{
				// Consume all tokens of the argument (until the end marker is reached)
				consume();

				if (_token == tokenid::unknown) // 'macro_replacement_argument' is 'tokenid::unknown'
					break;
				if (_token == tokenid::identifier && evaluate_identifier_as_macro())
					continue;

				input += _current_token_raw_data;
			}
			assert(_current_token_raw_data[0] == macro_replacement_argument);
			break;
		case macro_replacement_concat:
			input += arguments[index];
			break;
		case macro_replacement_stringize:
			// Adds backslashes to escape quotes
			input += escape_string(arguments[index], "\"");
			break;
		}
	}

	push(std::move(input));

	// Avoid expanding macros again that are referencing themselves
	_input_stack[_current_input_index].hidden_macros.insert(name);
}

bool reshadefx::preprocessor::create_macro_replacement_list(macro &definition)
{
	// Since the number of parameters is encoded in the string, it may not exceed the available size of a char
	if (definition.parameters.size() >= static_cast<size_t>(std::numeric_limits<char>::max()))
	{
		error(_token.location, "too many macro parameters");
		return false;
	}

	// Ignore whitespace preceding the replacement list
	accept(tokenid::space);

	bool next_concat = false;

	while (!peek(tokenid::end_of_line) && !peek(tokenid::end_of_file))
	{
		consume();

		switch (_token)
		{
		case tokenid::hash:
			if (accept(tokenid::hash, false))
			{
				if (definition.replacement_list.empty())
				{
					error(_token.location, "## cannot appear at start of macro expansion");
					return false;
				}
				if (peek(tokenid::end_of_line))
				{
					error(_token.location, "## cannot appear at end of macro expansion");
					return false;
				}

				// Remove any whitespace preceding or following the concatenation operator (so "a ## b" becomes "ab")
				if (definition.replacement_list.back() == ' ')
					definition.replacement_list.pop_back();
				accept(tokenid::space);

				// Disable macro expansion for any argument preceding or following the ## token concatenation operator
				if (definition.replacement_list.size() > 2 && definition.replacement_list[definition.replacement_list.size() - 2] == macro_replacement_argument)
					definition.replacement_list[definition.replacement_list.size() - 2] = macro_replacement_concat;
				next_concat = true;
				continue;
			}
			if (definition.is_function_like)
			{
				if (!expect(tokenid::identifier))
					return false;

				const auto it = std::find(definition.parameters.begin(), definition.parameters.end(), _token.literal_as_string);
				if (it == definition.parameters.end() && !(definition.is_variadic && _token.literal_as_string == "__VA_ARGS__"))
				{
					error(_token.location, "# must be followed by parameter name");
					return false;
				}

				// Start a # stringize operator
				definition.replacement_list += macro_replacement_start;
				definition.replacement_list += macro_replacement_stringize;
				definition.replacement_list += static_cast<char>(std::distance(definition.parameters.begin(), it));
				next_concat = false;
				continue;
			}
			break;
		case tokenid::space:
			// Collapse all whitespace down to a single space
			if (definition.replacement_list.empty() || definition.replacement_list.back() != ' ')
				definition.replacement_list += ' ';
			continue;
		case tokenid::minus:
			// Special case to handle things like "#define NUM -1\n -NUM", which would otherwise result in "--1", making parsing fail
			if (definition.replacement_list.empty())
				definition.replacement_list += ' ';
			break;
		case tokenid::identifier:
			if (const auto it = std::find(definition.parameters.begin(), definition.parameters.end(), _token.literal_as_string);
				it != definition.parameters.end() || (definition.is_variadic && _token.literal_as_string == "__VA_ARGS__"))
			{
				definition.replacement_list += macro_replacement_start;
				definition.replacement_list += static_cast<char>(next_concat ? macro_replacement_concat : macro_replacement_argument);
				definition.replacement_list += static_cast<char>(std::distance(definition.parameters.begin(), it));
				next_concat = false;
				continue;
			}
			break;
		default:
			// Token needs no special handling, raw data is added to macro below
			break;
		}

		definition.replacement_list += _current_token_raw_data;
		next_concat = false;
	}

	// Trim whitespace following the replacement list
	if (definition.replacement_list.size() && definition.replacement_list.back() == ' ')
		definition.replacement_list.pop_back();

	return true;
}
