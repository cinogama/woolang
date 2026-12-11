#include "wo_afx.hpp"

using namespace std;
using namespace wo;

namespace wo
{
    bool compile_entry(
        const char* virtual_src_path,
        const optional<const void*>& src_may_null,
        size_t src_len,
        const optional<lexer*>& append_macro_define_to_this_lexer,
        woort_IRv2DebugLevel debug_level,
        optional<woort_CodeEnv*>* out_env_if_success,
        optional<unique_ptr<lexer>>* out_lexer_if_failed);
}

namespace wo
{
    using namespace ast;
    using namespace std;
    macro::macro(lexer& lex, lexer::peeked_token_t* peeked_token)
        : _macro_codes(nullopt)
        , filename(lex.m_source_path.value())
    {
        /*
        #macro PRINT_HELLOWORLD
        {
            return @"std::println("Helloworld")"@;
        }

        PRINT_HELLOWORLD!;
        */
        macro_name = *peeked_token->m_token_text;
        begin_row = peeked_token->m_token_begin[0];
        begin_col = peeked_token->m_token_begin[1];
        end_col = peeked_token->m_token_end[1];
        end_row = peeked_token->m_token_end[0];

        lex.move_forward(true);

        size_t scope_count = 1;
        if (lex.peek(true)->m_lex_type != lex_type::l_left_curly_braces)
        {
            lex.produce_lexer_error(lexer::msglevel_t::error, diagnose::lexer::err_here_should_have{ u8"{" });
            return;
        }

        auto macro_begin_place = lex.m_source_stream->tellg();

        lex.consume_forward();

        auto source_path = *lex.m_source_path.value();
        char* _path_ens = woort_u8enstring(source_path.data(), source_path.size(), 0);
        string _path_str(_path_ens ? _path_ens : "");
        woort_free(_path_ens);
        const string line_mark = "#line "
            + _path_str
            + " "
            + to_string(lex._m_row_counter + 1)
            + " "
            + to_string(lex._m_col_counter - 1);

        string macro_anylzing_src =
            line_mark + R"(
import woo::macro;
extern func macro_entry(lexer: std::lexer)=> string
{
    do lexer;
)" + line_mark + "{";

        bool meet_eof = false;
        do
        {
            auto* readed_token = lex.peek(true);

            if (readed_token->m_lex_type == lex_type::l_right_curly_braces)
                scope_count--;
            else if (readed_token->m_lex_type == lex_type::l_left_curly_braces)
                scope_count++;
            else if (readed_token->m_lex_type == lex_type::l_eof)
            {
                scope_count = 0;
                meet_eof = true;
            }
            lex.consume_forward();

        } while (scope_count);

        if (meet_eof)
            lex.produce_lexer_error(lexer::msglevel_t::error, diagnose::lexer::err_unexpected_eof{});
        else
        {
            auto macro_end_place = lex.m_source_stream->tellg();
            lex.m_source_stream->seekg(macro_begin_place);

            vector<char> macro_content;

            while (lex.m_source_stream->tellg() < macro_end_place)
            {
                int ch = lex.m_source_stream->read_char();
                if (ch == EOF)
                    break;
                macro_content.push_back(static_cast<char>(ch));
            }
            macro_content.push_back('\0');

            auto macro_virtual_file_src = lex.m_shared_context->register_temp_virtual_file(
                (macro_anylzing_src + macro_content.data() + "\nreturn \"\";}").c_str());

            lexer::imported_source_path_set_t origin_linked_sources;
            lexer::who_import_me_map_t origin_import_relationships;
            lexer::export_import_map_t origin_export_imports;

            origin_linked_sources.swap(lex.m_shared_context->m_linked_script_path_set);
            origin_import_relationships.swap(lex.m_shared_context->m_who_import_me_map_tree);
            origin_export_imports.swap(lex.m_shared_context->m_export_import_map);

            lex.begin_trying_block();

            optional<unique_ptr<lexer>> out_if_failed_lexer;
            if (!compile_entry(
                macro_virtual_file_src,
                nullopt,
                0,
                &lex,
                lex.get_debug_level(),
                &_macro_codes,
                &out_if_failed_lexer))
            {
                auto macro_error_frame = std::move(lex.get_current_error_frame());
                lex.end_trying_block();

                lex.produce_lexer_error(lexer::msglevel_t::error, diagnose::lexer::err_failed_to_compile_macro_controlor{});
                for (auto& error_message : macro_error_frame)
                {
                    auto layer = error_message.m_layer;
                    lex.record_message(std::move(error_message)).m_layer = layer;
                }
            }
            else
            {
                lex.end_trying_block();

                auto shared_vm_may_null = lex.m_shared_context->get_or_create_macro_vm();

                wo_assert(_macro_codes.value() != nullptr
                    && shared_vm_may_null.has_value());

                woort_vm* const shared_vm = shared_vm_may_null.value();
                woort_vm* const last_vm = woort_vm_swap(shared_vm);

                bool macro_failed = false;

                // Donot jit to make debug friendly.
                if (WOORT_VM_CALL_STATUS_NORMAL
                    != woort_bootup(WOORT_IGNORE, _macro_codes.value(), false))
                {
                    macro_failed = true;

                    lex.produce_lexer_error(
                        lexer::msglevel_t::error,
                        diagnose::lexer::err_failed_to_run_macro_controlor{
                        macro_name.c_str(),
                        woort_vm_get_runtime_error(shared_vm) });
                }
                (void)woort_vm_swap(last_vm);

                if (macro_failed)
                    lex.m_shared_context->drop_macro_vm();
            }

            // Restore states.
            origin_linked_sources.swap(lex.m_shared_context->m_linked_script_path_set);
            origin_import_relationships.swap(lex.m_shared_context->m_who_import_me_map_tree);
            origin_export_imports.swap(lex.m_shared_context->m_export_import_map);
        }
    }


    const unordered_map<string, lex_type> lexer::_lex_operator_list =
    {
        {"+",      {lex_type::l_add}},
        {"-",      {lex_type::l_sub}},
        {"*",      {lex_type::l_mul}},
        {"/",      {lex_type::l_div}},
        {"%",      {lex_type::l_mod}},
        {"=",      {lex_type::l_assign}},
        {"+=",     {lex_type::l_add_assign}},
        {"-=",     {lex_type::l_sub_assign}},
        {"*=",     {lex_type::l_mul_assign}},
        {"/=",     {lex_type::l_div_assign}},
        {"%=",     {lex_type::l_mod_assign}},
        {":=",     {lex_type::l_value_assign}},
        {"+:=",    {lex_type::l_value_add_assign}},
        {"-:=",    {lex_type::l_value_sub_assign}},
        {"*:=",    {lex_type::l_value_mul_assign}},
        {"/:=",    {lex_type::l_value_div_assign}},
        {"%:=",    {lex_type::l_value_mod_assign}},
        {"+:",     {lex_type::l_value_add_assign}},
        {"-:",     {lex_type::l_value_sub_assign}},
        {"*:",     {lex_type::l_value_mul_assign}},
        {"/:",     {lex_type::l_value_div_assign}},
        {"%:",     {lex_type::l_value_mod_assign}},
        {"==",     {lex_type::l_equal}},                // ==
        {"!=",     {lex_type::l_not_equal}},            // !=
        {">=",     {lex_type::l_larg_or_equal}},        // >=
        {"<=",     {lex_type::l_less_or_equal}},        // <=
        {"<",      {lex_type::l_less}},                 // <
        {">",      {lex_type::l_larg}},                 // >
        {"&&",     {lex_type::l_land}},                 // &&
        {"||",     {lex_type::l_lor}},                  // ||
        {"|",      {lex_type::l_or}},                  // ||
        {"!",      {lex_type::l_lnot}},                  // !=
        {"::",     {lex_type::l_scopeing}},
        {":<",     {lex_type::l_template_using_begin}},
        {",",      {lex_type::l_comma}},
        {":",      {lex_type::l_typemark}},
        {".",      {lex_type::l_index_point}},
        {"..",     {lex_type::l_double_index_point}},
        {"...",    {lex_type::l_variadic_sign}},
        {"[",      {lex_type::l_index_begin}},
        {"]",      {lex_type::l_index_end}},
        {"->",     {lex_type::l_direct }},
        {"|>",     {lex_type::l_direct }},
        {"<|",     {lex_type::l_inv_direct}},
        {"=>",     {lex_type::l_function_result }},
        {"=>>",    {lex_type::l_bind_monad }},
        {"->>",    {lex_type::l_map_monad }},
        {"@",      {lex_type::l_at }},
        {"?",      {lex_type::l_question }},
        {"\\",     {lex_type::l_lambda}},
    };
    const unordered_map<string, lex_type> lexer::_key_word_list =
    {
        {"alias", {lex_type::l_alias} },
        {"as", {lex_type::l_as}},
        {"break", {lex_type::l_break}},
        {"continue", {lex_type::l_continue}},
        {"defer", {lex_type::l_defer}},
        {"do", {lex_type::l_do}},
        {"else", {lex_type::l_else}},
        {"enum", {lex_type::l_enum}},
        {"export", {lex_type::l_export}},
        {"extern", {lex_type::l_extern}},
        {"false", {lex_type::l_false}},
        {"for", {lex_type::l_for}},
        {"func", {lex_type::l_func}},
        {"if", {lex_type::l_if}},
        {"immut", {lex_type::l_immut}},
        {"import", {lex_type::l_import}},
        {"internal", {lex_type::l_internal}},
        {"is", {lex_type::l_is}},
        {"let", {lex_type::l_let }},
        {"local", {lex_type::l_local}},
        {"match", {lex_type::l_match}},
        {"mut", {lex_type::l_mut}},
        {"namespace", {lex_type::l_namespace}},
        {"nil", {lex_type::l_nil}},
        {"operator", {lex_type::l_operator}},
        {"pub", {lex_type::l_pub}},
        {"return", {lex_type::l_return}},
        {"static", {lex_type::l_static}},
        {"struct", {lex_type::l_struct}},
        {"true", {lex_type::l_true}},
        {"type", {lex_type::l_type}},
        {"typeid", {lex_type::l_typeid}},
        {"typeof", {lex_type::l_typeof}},
        {"raw", {lex_type::l_raw}},
        {"union", {lex_type::l_union}},
        {"using", {lex_type::l_using} },
        {"where", {lex_type::l_where}},
        {"while", {lex_type::l_while}},
    };
    int lexer::char_attribs_lookup_table[128] = {};

    bool lexer::CachedIStream::CachedIStream::Location::operator < (const Location& rhs) const
    {
        if (m_page_index != rhs.m_page_index)
            return m_page_index < rhs.m_page_index;
        return m_offset_in_page < rhs.m_offset_in_page;
    }
    lexer::CachedIStream::CachedIStream(unique_ptr<istream>&& source_stream)
        : m_stream(std::move(source_stream))
        , m_page_counter(m_stream->tellg())
        , m_cached_size(0)
        , m_readed_size(0)
        , m_eof_flag(false)
    {}

    bool lexer::CachedIStream::fill()
    {
        if (m_readed_size < m_cached_size)
            return true;

        if (m_eof_flag)
            return false;

        if (m_stream->eof()
            || m_stream->fail()
            || m_stream->bad())
        {
            m_eof_flag = true;
            return false;
        }

        // Fetch current page index.
        m_page_counter = m_stream->tellg();

        m_stream->read(m_cache_buffer, CACHE_PAGE_SIZE);
        m_cached_size = static_cast<size_t>(m_stream->gcount());
        m_readed_size = 0;

        if (m_cached_size < CACHE_PAGE_SIZE)
            m_eof_flag = true;

        return m_cached_size > 0;
    }

    lexer::CachedIStream::Location lexer::CachedIStream::tellg()
    {
        Location loc;
        loc.m_page_index = m_page_counter;
        loc.m_offset_in_page = m_readed_size;

        return loc;
    }
    void lexer::CachedIStream::seekg(const Location& loc)
    {
        if (m_page_counter != loc.m_page_index)
        {
            m_stream->clear(); // Clear eof and fail bits.
            m_stream->seekg(loc.m_page_index);

            m_cached_size = 0;
            m_readed_size = 0;
            m_eof_flag = false;

            fill();
        }
        m_readed_size = loc.m_offset_in_page;
    }

    int lexer::CachedIStream::read_char()
    {
        if (!fill())
            return EOF;
        return static_cast<int>(
            static_cast<uint8_t>(
                m_cache_buffer[m_readed_size++]));
    }
    int lexer::CachedIStream::peek_char()
    {
        if (!fill())
            return EOF;
        return static_cast<int>(
            static_cast<uint8_t>(
                m_cache_buffer[m_readed_size]));
    }
    const string& lexer::compiler_message_t::unwrap_describe() const
    {
        // Must be `describe_t`.
        return get<describe_t>(m_describe).m_desc;
    }

    const string& lexer::compiler_message_t::filename() const
    {
        if (const auto* done = get_if<describe_t>(&m_describe))
            return done->m_path;
        return *get<pending_diagnose_t>(m_describe).m_filename;
    }
    string lexer::compiler_message_t::to_string(bool need_ansi_describe)
    {
        using namespace std;

        if (need_ansi_describe)
            return (
                m_level == msglevel_t::error
                ? (ANSI_HIR "error" ANSI_RST)
                : (ANSI_HIC "infom" ANSI_RST)
                )
            + (" (" + std::to_string(m_range_begin[0] + 1) + "," + std::to_string(m_range_begin[1]))
            + (") " + unwrap_describe());
        else
            return (
                m_level == msglevel_t::error
                ? ("error")
                : ("infom")
                )
            + (" (" + std::to_string(m_range_begin[0] + 1) + "," + std::to_string(m_range_begin[1]))
            + (") " + unwrap_describe());
    }
    bool lexer::compiler_message_t::compare_is_same(const compiler_message_t& another) const
    {
        if (m_level == another.m_level
            && m_range_begin[0] == another.m_range_begin[0]
            && m_range_begin[1] == another.m_range_begin[1]
            && m_range_end[0] == another.m_range_end[0]
            && m_range_end[1] == another.m_range_end[1]
            && filename() == another.filename())
        {
            const auto* payload = get_if<pending_diagnose_t>(&m_describe);
            const auto* another_payload = get_if<pending_diagnose_t>(&another.m_describe);
            if (payload != nullptr && another_payload != nullptr)
            {
                return payload->m_payload->same_as(*another_payload->m_payload);
            }
            else if (payload == nullptr && another_payload == nullptr)
                return unwrap_describe() == another.unwrap_describe();
        }
        return false;
    }
    ///////////////////////////////////////////////////

    optional<const char*> lexer::lex_is_operate_type(lex_type tt)
    {
        for (auto& [op_str, op_type] : _lex_operator_list)
        {
            if (op_type == tt)
                return op_str.c_str();
        }
        return nullopt;
    }
    optional<const char*> lexer::lex_is_keyword_type(lex_type tt)
    {
        for (auto& [op_str, op_type] : _key_word_list)
        {
            if (op_type == tt)
                return op_str.c_str();
        }
        return nullopt;
    }
    lex_type lexer::lex_is_valid_operator(const string& op)
    {
        if (auto fnd = _lex_operator_list.find(op); fnd != _lex_operator_list.end())
            return fnd->second;

        return lex_type::l_error;
    }
    lex_type lexer::lex_is_keyword(const string& op)
    {
        if (auto fnd = _key_word_list.find(op); fnd != _key_word_list.end())
            return fnd->second;

        return lex_type::l_error;
    }

    void lexer::init_char_lookup_table()
    {
        for (int i = 0; i < 128; ++i)
        {
            int attribs = lexer::char_attribs::NONE;
            if (lexer::_lex_isoperatorch(i))
                attribs |= lexer::char_attribs::OPERATOR;
            if (lexer::_lex_isspace(i))
                attribs |= lexer::char_attribs::SPACE;
            if (lexer::_lex_isalpha(i))
                attribs |= lexer::char_attribs::ALPHA;
            if (lexer::_lex_isidentbeg(i))
                attribs |= lexer::char_attribs::IDENT_BEGIN;
            if (lexer::_lex_isident(i))
                attribs |= lexer::char_attribs::IDENT;
            if (lexer::_lex_isalnum(i))
                attribs |= lexer::char_attribs::ALNUM;
            if (lexer::_lex_isdigit(i))
                attribs |= lexer::char_attribs::DIGIT;
            if (lexer::_lex_isxdigit(i))
                attribs |= lexer::char_attribs::XDIGIT;
            if (lexer::_lex_isodigit(i))
                attribs |= lexer::char_attribs::ODIGIT;
            lexer::char_attribs_lookup_table[i] = attribs;
        }
    }

    bool lexer::_lex_isoperatorch(int ch)
    {
        const static unordered_set<char> operator_char_set = []() {
            unordered_set<char> _result;
            for (auto& [_operator, operator_info] : _lex_operator_list)
                for (char wch : _operator)
                    _result.insert(wch);
            return _result;
            }();

        if (ch == EOF)
            return false;

        if (ch > 0x7F)
            return false;

        return operator_char_set.find(static_cast<char>(ch)) != operator_char_set.end();
    }
    bool lexer::_lex_isspace(int ch)
    {
        if (ch == EOF)
            return false;

        if (ch > 0x7F)
            return false;

        return ch == 0 || isspace(ch);
    }
    bool lexer::_lex_isalpha(int ch)
    {
        // if ch can used as begin of identifier, return true
        if (ch == EOF)
            return false;

        if (ch > 0x7F)
            // Treate all non ascii characters as alpha
            return true;

        return isalpha(ch);
    }
    bool lexer::_lex_isidentbeg(int ch)
    {
        // if ch can used as begin of identifier, return true
        if (ch == EOF)
            return false;

        if (ch > 0x7F)
            // Treate all non ascii characters as alpha
            return true;

        return isalpha(ch) || ch == '_';
    }
    bool lexer::_lex_isident(int ch)
    {
        // if ch can used as begin of identifier, return true
        if (ch == EOF)
            return false;

        if (ch > 0x7F)
            // Treate all non ascii characters as alpha
            return true;

        return isalnum(ch) || ch == '_';
    }
    bool lexer::_lex_isalnum(int ch)
    {
        // if ch can used in identifier (not first character), return true
        if (ch == EOF)
            return false;

        if (ch > 0x7F)
            // Treate all non ascii characters as alpha
            return true;

        return isalnum(ch);
    }
    bool lexer::_lex_isdigit(int ch)
    {
        if (ch == EOF)
            return false;

        if (ch > 0x7F)
            // Treate all non ascii characters as alpha
            return false;

        return isdigit(ch);
    }
    bool lexer::_lex_isxdigit(int ch)
    {
        if (ch == EOF)
            return false;

        if (ch > 0x7F)
            // Treate all non ascii characters as alpha
            return false;

        return isxdigit(ch);
    }
    bool lexer::_lex_isodigit(int ch)
    {
        if (ch == EOF)
            return false;

        return ch >= '0' && ch <= '7';
    }

    bool lexer::lex_isoperatorch(int ch)
    {
        if (ch == EOF)
            return false;

        if (ch > 0x7F)
            return false;

        return (lexer::char_attribs_lookup_table[ch] & lexer::char_attribs::OPERATOR) != 0;
    }
    bool lexer::lex_isspace(int ch)
    {
        if (ch == EOF)
            return false;

        if (ch > 0x7F)
            return false;

        return (lexer::char_attribs_lookup_table[ch] & lexer::char_attribs::SPACE) != 0;
    }
    bool lexer::lex_isalpha(int ch)
    {
        if (ch == EOF)
            return false;

        if (ch > 0x7F)
            // Treate all non ascii characters as alpha
            return true;

        return (lexer::char_attribs_lookup_table[ch] & lexer::char_attribs::ALPHA) != 0;
    }
    bool lexer::lex_isidentbeg(int ch)
    {
        if (ch == EOF)
            return false;

        if (ch > 0x7F)
            // Treate all non ascii characters as alpha
            return true;

        return (lexer::char_attribs_lookup_table[ch] & lexer::char_attribs::IDENT_BEGIN) != 0;
    }
    bool lexer::lex_isident(int ch)
    {
        if (ch == EOF)
            return false;

        if (ch > 0x7F)
            // Treate all non ascii characters as alpha
            return true;

        return (lexer::char_attribs_lookup_table[ch] & lexer::char_attribs::IDENT) != 0;
    }
    bool lexer::lex_isalnum(int ch)
    {
        if (ch == EOF)
            return false;

        if (ch > 0x7F)
            // Treate all non ascii characters as alpha
            return true;

        return (lexer::char_attribs_lookup_table[ch] & lexer::char_attribs::ALNUM) != 0;
    }
    bool lexer::lex_isdigit(int ch)
    {
        if (ch == EOF)
            return false;

        if (ch > 0x7F)
            // Treate all non ascii characters as alpha
            return false;

        return (lexer::char_attribs_lookup_table[ch] & lexer::char_attribs::DIGIT) != 0;
    }
    bool lexer::lex_isxdigit(int ch)
    {
        if (ch == EOF)
            return false;

        if (ch > 0x7F)
            // Treate all non ascii characters as alpha
            return false;

        return (lexer::char_attribs_lookup_table[ch] & lexer::char_attribs::XDIGIT) != 0;
    }
    bool lexer::lex_isodigit(int ch)
    {
        if (ch == EOF)
            return false;

        if (ch > 0x7F)
            // Treate all non ascii characters as alpha
            return false;

        return (lexer::char_attribs_lookup_table[ch] & lexer::char_attribs::ODIGIT) != 0;
    }

    int lexer::lex_hextonum(int ch)
    {
        wo_assert(lex_isxdigit(ch));

        if (ch >= '0' && ch <= '9')
        {
            return ch - '0';
        }
        else if (ch >= 'A' && ch <= 'F')
        {
            return ch - 'A' + 10;
        }
        else if (ch >= 'a' && ch <= 'f')
        {
            return ch - 'a' + 10;
        }

        return -1;
    }
    int lexer::lex_octtonum(int ch)
    {
        wo_assert(lex_isodigit(ch));

        return ch - '0';
    }

    uint64_t lexer::read_from_unsigned_literal(const char* text)
    {
        uint64_t base = 10;
        uint64_t result = 0;

        if (text[0] == '0')
        {
            if (text[1] == 0)
                return 0;

            switch (text[1])
            {
            case 'X':
            case 'x':
                base = 16;
                text = text + 2;
                break;
            case 'B':
            case 'b':
                base = 2;
                text = text + 2;
                break;
            default:
                base = 8;
                ++text;
                break;
            }
        }
        while (*text)
        {
            if (*text == 'H' || *text == 'h')
                break;
            result = base * result + lexer::lex_hextonum(*text);
            ++text;
        }
        return result;
    }
    int64_t lexer::read_from_literal(const char* text)
    {
        if (text[0] == '-')
            return -(int64_t)read_from_unsigned_literal(text + 1);
        return (int64_t)read_from_unsigned_literal(text);
    }
    lexer::SharedContext::SharedContext(
        const optional<wo_pstring_t>& source_path,
        woort_IRv2DebugLevel debug_level)
        : m_macro_vm(nullopt)
        , m_debug_level(debug_level)
    {
        // Make sure error frame has one frame.
        (void)m_error_frame.emplace_back();

        if (source_path.has_value())
            m_linked_script_path_set.insert(source_path.value());
    }
    lexer::SharedContext::~SharedContext()
    {
        wo_assert(!m_macro_vm.has_value());

        for (auto vpath : m_temp_virtual_file_path)
            wo_assure(woort_vfs_remove(vpath.c_str()));
    }
    optional<woort_vm*> lexer::SharedContext::get_or_create_macro_vm()
    {
        if (!m_macro_vm.has_value())
        {
            woort_vm* const vm = woort_vm_create();
            if (vm != nullptr)
                m_macro_vm.emplace(vm);
        }
        return m_macro_vm;
    }
    void lexer::SharedContext::drop_macro_vm()
    {
        if (m_macro_vm.has_value())
        {
            woort_vm_close(m_macro_vm.value());
            m_macro_vm.reset();
        }
    }
    void lexer::SharedContext::drop_macro_vm_and_code_env()
    {
        for (auto& [_name, m] : m_declared_macro_list)
        {
            (void)_name;

            if (m.has_value())
            {
                auto& codes = m.value()->_macro_codes;
                if (codes.has_value())
                {
                    woort_codeenv_drop(codes.value());
                    codes.reset();
                }
            }
        }

        drop_macro_vm();
    }
    const char* lexer::SharedContext::register_temp_virtual_file(const char* context)
    {
        // String pool is available during compiling.
        // We can use it directly.
        char temp_path[64];
        (void)snprintf(temp_path, 64, "woo/tmp/%p-%zu", this, m_temp_virtual_file_path.size());

        wo_assure(woort_vfs_create(temp_path, context, strlen(context), true));

        return m_temp_virtual_file_path.emplace_back(temp_path).c_str();
    }
    lexer::lexer(
        optional<lexer*> who_import_me,
        const optional<wo_pstring_t>& source_path,
        optional<unique_ptr<istream>>&& source_stream,
        optional<wo_pstring_t> source_group,
        woort_IRv2DebugLevel debug_level)
        : m_who_import_me(who_import_me)
        , m_source_path(source_path)
        , m_source_group(source_group.has_value() ? source_group : source_path)
        , m_source_stream{}
        //
        , m_shared_context(
            who_import_me.has_value()
            // Share from root script.
            ? who_import_me.value()->m_shared_context
            // Create for root script.
            : make_shared<SharedContext>(source_path, debug_level))
        //
        , _m_peeked_tokens{}
        , _m_row_counter(0)
        , _m_col_counter(0)
        , _m_this_token_pre_begin_row(0)
        , _m_this_token_pre_begin_col(0)
        , _m_this_token_begin_row(0)
        , _m_this_token_begin_col(0)
        , _m_in_format_string(false)
        , _m_curry_count_in_format_string(0)
    {
        if (source_stream)
        {
            m_source_stream =
                make_unique<CachedIStream>(
                    std::move(source_stream.value()));
        }
        else
        {
            wo_assert(source_path.has_value());
            (void)record_parser_error(
                lexer::msglevel_t::error,
                diagnose::parser::err_cannot_open_file{
                source_path.value()->c_str() });
        }
    }
    woort_IRv2DebugLevel lexer::get_debug_level() const
    {
        return m_shared_context->m_debug_level;
    }
    void lexer::drop_macro_vm_and_code_env()
    {
        m_shared_context->drop_macro_vm_and_code_env();
    }
    size_t lexer::get_error_frame_layer() const
    {
        return m_shared_context->m_error_frame.size();
    }
    lexer::compiler_message_list_t& lexer::get_current_error_frame()
    {
        return m_shared_context->m_error_frame.back();
    }
    lexer::compiler_message_list_t& lexer::get_root_error_frame()
    {
        return m_shared_context->m_error_frame.front();
    }
    bool lexer::check_source_path_has_been_linked_in(wo_pstring_t full_path)
    {
        return !m_shared_context->m_linked_script_path_set.insert(full_path).second;
    }
    bool lexer::check_source_has_been_imported_by_specify_source(
        wo_pstring_t checking_path, wo_pstring_t current_path) const
    {
        if (checking_path == current_path)
            return true;

        auto fnd = m_shared_context->m_who_import_me_map_tree.find(checking_path);
        if (fnd != m_shared_context->m_who_import_me_map_tree.end())
        {
            return fnd->second.find(current_path) != fnd->second.end();
        }
        return false;
    }
    void lexer::record_import_relationship(wo_pstring_t imported_path, bool export_imports)
    {
        // Use the stable source-group identity (defaults to m_source_path for
        // normal files) so the REPL's per-eval unique VFS paths don't
        // fragment the import-relationship map across lines.
        auto* my_source_path = m_source_group.value();
        auto& who_import_me_map_tree = m_shared_context->m_who_import_me_map_tree;
        auto& export_import_map = m_shared_context->m_export_import_map;

        // Record forward and backward import relationship.
        who_import_me_map_tree[imported_path].insert(
            my_source_path);

        for (auto* export_import : export_import_map[imported_path])
            who_import_me_map_tree[export_import].insert(
                my_source_path);

        if (export_imports)
        {
            // Update the import relationship for who-import-me;
            for (auto& who_import_me : who_import_me_map_tree[my_source_path])
                who_import_me_map_tree[imported_path].insert(who_import_me);

            // Update export map.
            export_import_map[my_source_path].insert(
                imported_path);
        }
    }
    void lexer::import_ast_tree(AstBase* astbase)
    {
        m_imported_ast_tree_list.push_back(astbase);
    }
    int lexer::peek_char()
    {
        int ch = m_source_stream->peek_char();

        if (ch == '\r')
            return '\n';

        return static_cast<int>(ch);
    }
    int lexer::read_char()
    {
        int ch = m_source_stream->read_char();

        switch (ch)
        {
        case '\r':
            if (peek_char() == '\n')
                // Eat \r\n as \n
                (void)m_source_stream->read_char();
            [[fallthrough]];
        case '\n':
            _m_col_counter = 0;
            ++_m_row_counter;

            return '\n';
        default:
            ++_m_col_counter;
            return ch;
        }
    }

    lexer::compiler_message_t& lexer::record_message(compiler_message_t&& message)
    {
        auto& emplaced_message =
            m_shared_context->m_error_frame.back().emplace_back(std::move(message));

        emplaced_message.m_layer
            = m_shared_context->m_error_frame.size() - 1 + (
                emplaced_message.m_level == msglevel_t::error ? 0 : 1);
        return emplaced_message;
    }
    lexer::compiler_message_t& lexer::append_message(const compiler_message_t& message)
    {
        auto& emplaced_message = m_shared_context->m_error_frame.back().emplace_back(message);

        emplaced_message.m_layer
            = m_shared_context->m_error_frame.size() - 1 + (
                emplaced_message.m_level == msglevel_t::error ? 0 : 1);
        return emplaced_message;
    }

    void lexer::realize_pending_diagnose(LangContext* lang)
    {
        for (auto& frame : m_shared_context->m_error_frame)
        {
            for (auto& message : frame)
            {
                if (auto* pending = get_if<compiler_message_t::pending_diagnose_t>(&message.m_describe);
                    pending != nullptr)
                {
                    wo_assert(pending->m_payload != nullptr
                        && pending->m_filename != nullptr);

                    message.m_describe = compiler_message_t::describe_t{
                        *pending->m_filename,
                        pending->m_payload->render(lang)
                    };
                }
            }
        }
    }

    bool lexer::root_frame_already_has_message(const compiler_message_t& message) const
    {
        const compiler_message_list_t& root_frame
            = m_shared_context->m_error_frame.front();

        for (const auto& existed : root_frame)
        {
            if (existed.compare_is_same(message))
                return true;
        }
        return false;
    }

    void lexer::produce_token(lex_type type, string&& moved_token_text)
    {
        wo_pstring_t interned_text = wstring_pool::get_pstr(moved_token_text);
        _m_peeked_tokens.emplace(
            peeked_token_t
            {
                type,
                interned_text,
                {
                    _m_this_token_begin_row,
                    _m_this_token_begin_col,
                    _m_this_token_pre_begin_row,
                    _m_this_token_pre_begin_col
                },
                { _m_row_counter, _m_col_counter },
            });
    }
    void lexer::token_pre_begin_here()
    {
        _m_this_token_pre_begin_row = _m_row_counter;
        _m_this_token_pre_begin_col = _m_col_counter;
    }
    void lexer::token_begin_here()
    {
        _m_this_token_begin_row = _m_row_counter;
        _m_this_token_begin_col = _m_col_counter;
    }
    lexer::peeked_token_t* lexer::peek(bool ignore_comment)
    {
        for (;;)
        {
            while (_m_peeked_tokens.empty())
                move_forward(ignore_comment);

            wo_assert(!_m_peeked_tokens.empty());
            lexer::peeked_token_t* peeked_token = &_m_peeked_tokens.front();

            switch (peeked_token->m_lex_type)
            {
            case lex_type::l_macro:
            {
                // We need to expand this macro here.
                wo_pstring_t macro_name_pstr = peeked_token->m_token_text;
                _m_peeked_tokens.pop();

                if (!try_handle_macro(macro_name_pstr))
                {
                    wo_assert(!_m_peeked_tokens.empty());
                    return &_m_peeked_tokens.front();
                }
                continue;
            }
            case lex_type::l_line_comment:
            case lex_type::l_block_comment:
            case lex_type::L_shebang_comment:
                if (ignore_comment)
                {
                    _m_peeked_tokens.pop();
                    continue;
                }
                break;
            default:
                break;
            }
            return peeked_token;
        }
    }
    bool lexer::has_error() const
    {
        return !m_shared_context->m_error_frame.back().empty();
    }
    wo_pstring_t lexer::get_source_path() const
    {
        return m_source_path.value();
    }
    wo_pstring_t lexer::get_source_group() const
    {
        return m_source_group.value();
    }
    size_t lexer::get_error_frame_count_for_debug() const
    {
        return m_shared_context->m_error_frame.size();
    }
    const optional<lexer*>& lexer::get_who_import_me() const
    {
        return m_who_import_me;
    }

    const lexer::imported_source_path_set_t& lexer::get_linked_script_paths() const
    {
        return m_shared_context->m_linked_script_path_set;
    }

    const lexer::who_import_me_map_t& lexer::get_import_relationships() const
    {
        return m_shared_context->m_who_import_me_map_tree;
    }

    const lexer::who_import_me_map_t& lexer::get_export_import_map() const
    {
        return m_shared_context->m_export_import_map;
    }

    void lexer::register_imported_sources(
        const imported_source_path_set_t& linked_sources,
        const who_import_me_map_t& import_relationships,
        const who_import_me_map_t& export_imports)
    {
        // Restore all three structures verbatim (merge into the fresh shared
        // context). The import tree and export map start empty on a
        // just-created context, so merging them is a faithful copy: the full
        // transitive closure built by record_import_relationship and the
        // re-export chains are preserved across REPL evals instead of being
        // flattened to a single level.
        //
        // m_linked_script_path_set differs: the SharedContext ctor
        // pre-inserts this lexer's own source_path, so the merge is a union
        // that keeps both the new eval's own path and the prior session's
        // linked paths.
        auto& linked_set = m_shared_context->m_linked_script_path_set;
        for (wo_pstring_t src : linked_sources)
            linked_set.insert(src);

        auto& tree = m_shared_context->m_who_import_me_map_tree;
        for (const auto& entry : import_relationships)
            for (wo_pstring_t importer : entry.second)
                tree[entry.first].insert(importer);

        auto& exp_map = m_shared_context->m_export_import_map;
        for (const auto& entry : export_imports)
            for (wo_pstring_t reexported : entry.second)
                exp_map[entry.first].insert(reexported);
    }
    void lexer::get_now_location(size_t* out_row, size_t* out_col) const
    {
        *out_row = _m_row_counter;
        *out_col = _m_col_counter;
    }

    void lexer::begin_trying_block()
    {
        m_shared_context->m_error_frame.emplace_back();
    }
    void lexer::end_trying_block()
    {
        m_shared_context->m_error_frame.pop_back();
    }
    void lexer::consume_forward()
    {
        if (!_m_peeked_tokens.empty())
            _m_peeked_tokens.pop();
    }
    void lexer::move_forward(bool ignore_comment)
    {
        if (size_t count = _m_peeked_tokens.size(); count > 0)
        {
            _m_peeked_tokens.pop();
            if (count > 1)
                return;
        }

        int readed_char;
        token_pre_begin_here();

    label_comment_skipped_and_re_continue_here:

        do
        {
            readed_char = read_char();
            if (!lexer::lex_isspace(readed_char))
                break;
        } while (true);

        // Mark token begin place.
        token_begin_here();
        if (_m_this_token_begin_col != 0)
            // Shift 1 col.
            --_m_this_token_begin_col;

        // Check if comment?

        string token_literal_result;
        auto append_result_char =
            [&token_literal_result](int ch) {token_literal_result.push_back(static_cast<char>(ch)); };
        auto append_result_char_serial =
            [&token_literal_result](const char* serial, size_t len) {token_literal_result.append(serial, len); };

        // Format string.
        bool is_format_string_begin = false, is_format_string_middle = false;
        switch (readed_char)
        {
        case '/':
        {
            int peeked_char = peek_char();
            if (peeked_char == '/')
            {
                // Skip '/'
                (void)read_char();

                for (;;)
                {
                    peeked_char = peek_char();

                    if (peeked_char == '\n' || peeked_char == EOF)
                        break;

                    (void)read_char();

                    if (!ignore_comment)
                        append_result_char(peeked_char);
                }
                if (ignore_comment)
                    goto label_comment_skipped_and_re_continue_here;
                else
                    return produce_token(lex_type::l_line_comment, std::move(token_literal_result));
            }
            else if (peeked_char == '*')
            {
                // Skip '/'
                (void)read_char();

                // Skip to next '*/'
                for (;;)
                {
                    peeked_char = read_char();

                    if (peeked_char == EOF)
                        break;
                    else if (peeked_char == '*')
                    {
                        peeked_char = read_char();
                        if (peeked_char == EOF || peeked_char == '/')
                            break;

                        if (!ignore_comment)
                            append_result_char('*');
                    }

                    if (!ignore_comment)
                        append_result_char(peeked_char);
                }
                if (ignore_comment)
                    goto label_comment_skipped_and_re_continue_here;
                else
                    return produce_token(lex_type::l_block_comment, std::move(token_literal_result));
            }
            else
                goto checking_valid_operator;
        }
        case ';':
        {
            append_result_char(readed_char);
            return produce_token(lex_type::l_semicolon, std::move(token_literal_result));
        }
        case '@':
        {
            // @"(Example string "without" '\' it will be very happy!)"
            if (int tmp_ch = peek_char(); tmp_ch == '"')
            {
                (void)read_char();

                int following_ch;
                while (true)
                {
                    following_ch = read_char();
                    if (following_ch == '"' && peek_char() == '@')
                    {
                        (void)read_char();
                        return produce_token(lex_type::l_literal_raw_string, std::move(token_literal_result));
                    }

                    if (following_ch != EOF)
                        append_result_char(following_ch);
                    else
                        return produce_lexer_error(msglevel_t::error, diagnose::lexer::err_unexpected_eof{});
                }
            }
            else
                goto checking_valid_operator;

            wo_error("Cannot be here.");
        }
        case '\'':
        case '"':
        {
            int following_ch;
            while (true)
            {
                following_ch = read_char();
                if (following_ch == '"' && readed_char == '"')
                    return produce_token(lex_type::l_literal_string, std::move(token_literal_result));
                else if (following_ch == '\'' && readed_char == '\'')
                {
                    switch (woort_u8strnlen(token_literal_result.data(), token_literal_result.size()))
                    {
                    case 0:
                        return produce_lexer_error(
                            msglevel_t::error, diagnose::lexer::err_no_char_in_char{});
                    case 1:
                        return produce_token(
                            lex_type::l_literal_char,
                            std::move(token_literal_result));
                    default:
                        return produce_lexer_error(
                            msglevel_t::error, diagnose::lexer::err_too_many_char_in_char{});
                    }
                    wo_error("Cannot be here.");
                }

                if (following_ch != EOF && following_ch != '\n')
                {
                    if (following_ch == '\\')
                    {
                        // Escape character
                        int escape_ch = read_char();
                        switch (escape_ch)
                        {
                        case '\'':
                        case '"':
                        case '?':
                        case '\\':
                            append_result_char(escape_ch); break;
                        case 'a':
                            append_result_char('\a'); break;
                        case 'b':
                            append_result_char('\b'); break;
                        case 'f':
                            append_result_char('\f'); break;
                        case 'n':
                            append_result_char('\n'); break;
                        case 'r':
                            append_result_char('\r'); break;
                        case 't':
                            append_result_char('\t'); break;
                        case 'v':
                            append_result_char('\v'); break;
                        case '0': case '1': case '2': case '3':
                        case '4': case '5': case '6': case '7':
                        {
                            // oct 1byte
                            int oct_ascii = escape_ch - '0';
                            for (int i = 0; i < 2; i++)
                            {
                                if (lexer::lex_isodigit(peek_char()))
                                {
                                    oct_ascii *= 8;
                                    oct_ascii += lexer::lex_hextonum(read_char());
                                }
                                else
                                    break;
                            }
                            append_result_char(oct_ascii);
                            break;
                        }
                        case 'x':
                        {
                            // hex 1byte
                            uint8_t hex_ascii = 0;
                            for (int i = 0; i < 2; i++)
                            {
                                if (lexer::lex_isxdigit(peek_char()))
                                {
                                    hex_ascii *= 16;
                                    hex_ascii += static_cast<uint8_t>(lexer::lex_hextonum(read_char()));
                                }
                                else if (i == 0)
                                    goto str_escape_sequences_fail;
                                else
                                    break;
                            }
                            append_result_char(static_cast<char>(hex_ascii));
                            break;
                        }
                        case 'u':
                        {
                            // hex 1byte
                            char16_t hex_ascii[WOORT_UTF16MAXLEN] = {};
                            for (int i = 0; i < 4; i++)
                            {
                                if (lexer::lex_isxdigit(peek_char()))
                                {
                                    hex_ascii[0] *= 16;
                                    hex_ascii[0] += static_cast<char16_t>(lexer::lex_hextonum(read_char()));
                                }
                                else if (i == 0)
                                    goto str_escape_sequences_fail;
                                else
                                    break;
                            }

                            size_t u16_count = 1;
                            if (woort_u16hisurrogate(hex_ascii[0]))
                            {
                                if (read_char() != '\\'
                                    || read_char() != 'u')
                                    // Should be a surrogate pair.
                                    goto str_escape_sequences_fail;

                                for (int i = 0; i < 4; i++)
                                {
                                    if (lexer::lex_isxdigit(peek_char()))
                                    {
                                        hex_ascii[1] *= 16;
                                        hex_ascii[1] += static_cast<char16_t>(lexer::lex_hextonum(read_char()));
                                    }
                                    else if (i == 0)
                                        goto str_escape_sequences_fail;
                                    else
                                        break;
                                }
                                u16_count = 2;
                            }

                            char u8buf[WOORT_UTF8MAXLEN] = {};
                            size_t u8len;

                            if (u16_count != woort_u16exractu8(hex_ascii, u16_count, u8buf, &u8len))
                                goto str_escape_sequences_fail;

                            append_result_char_serial(u8buf, u8len);
                            break;
                        }
                        default:
                        str_escape_sequences_fail:
                            return produce_lexer_error(
                                msglevel_t::error,
                                diagnose::lexer::err_unknown_escseq_begin_with_ch{ escape_ch });
                        }
                    }
                    else
                        append_result_char(following_ch);
                }
                else if (readed_char == '\'')
                    return produce_lexer_error(
                        msglevel_t::error,
                        diagnose::lexer::err_unexpected_eol_in_char{});
                else
                    return produce_lexer_error(
                        msglevel_t::error,
                        diagnose::lexer::err_unexpected_eol_in_string{});
            }

            wo_error("Cannot be here.");
        }
        case '(':
        {
            append_result_char(readed_char);
            return produce_token(lex_type::l_left_brackets, std::move(token_literal_result));
        }
        case ')':
        {
            append_result_char(readed_char);

            return produce_token(lex_type::l_right_brackets, std::move(token_literal_result));
        }
        case '{':
        {
            append_result_char(readed_char);
            ++_m_curry_count_in_format_string;
            return produce_token(lex_type::l_left_curly_braces, std::move(token_literal_result));
        }
        case '}':
        {
            if (_m_in_format_string && _m_curry_count_in_format_string == 0)
            {
                is_format_string_middle = true;
                break;
            }
            append_result_char(readed_char);
            --_m_curry_count_in_format_string;
            return produce_token(lex_type::l_right_curly_braces, std::move(token_literal_result));
        }
        case '#':
        {
            if (peek_char() == '!')
            {
                // Is shebang, skip this line.
                // Skip '!'
                (void)read_char();

                int peeked_char;
                for (;;)
                {
                    peeked_char = peek_char();

                    if (peeked_char == '\n' || peeked_char == EOF)
                        break;

                    (void)read_char();

                    if (!ignore_comment)
                        append_result_char(peeked_char);
                }

                if (ignore_comment)
                    goto label_comment_skipped_and_re_continue_here;
                else
                    return produce_token(lex_type::L_shebang_comment, std::move(token_literal_result));
            }

            // ATTENTION, SECURE:
            //  Disable pragma if source_file == nullptr, it's in deserialize.
            //  Processing pragma here may lead to arbitrary code execution.
            if (!m_source_path.has_value())
            {
                append_result_char(readed_char);
                produce_token(lex_type::l_unknown_token, std::move(token_literal_result));
                return;
            }

            // Read sharp
            // #macro
            string pragma_name;
            if (lexer::lex_isidentbeg(peek_char()))
            {
                pragma_name += static_cast<char>(read_char());
                while (lexer::lex_isident(peek_char()))
                    pragma_name += static_cast<char>(read_char());
            }

            if (pragma_name == "macro")

            {
                // OK FINISH PRAGMA, CONTINUE
                auto* peeked_macro_name_token = peek(true);

                if (peeked_macro_name_token->m_lex_type != lex_type::l_identifier)
                {
                    produce_lexer_error(
                        msglevel_t::error,
                        diagnose::lexer::err_macro_name_should_be_identifier{});
                }

                auto insert_result = m_shared_context->m_declared_macro_list.insert(
                    make_pair(peeked_macro_name_token->m_token_text, nullopt));

                if (insert_result.second)
                {
                    // Insert successfully, create macro instance.
                    auto macro_instance = make_unique<macro>(*this, peeked_macro_name_token);

                    // Ok, apply macro instance.
                    if (macro_instance->_macro_codes.has_value())
                        insert_result.first->second = std::move(macro_instance);
                }
                else
                {
                    // Macro define already exist.
                    auto& defined_macro = insert_result.first->second;
                    if (defined_macro.has_value())
                    {
                        auto& defined_macro_instance = defined_macro.value();

                        if (defined_macro_instance->filename != this->m_source_path)
                        {
                            produce_lexer_error(
                                msglevel_t::error,
                                diagnose::lexer::err_unknown_repeat_macro_define{
                                defined_macro_instance->macro_name.c_str() });

                            (void)record_message(
                                compiler_message_t{
                                    msglevel_t::infom,
                                    { defined_macro_instance->begin_row, defined_macro_instance->begin_col },
                                    { defined_macro_instance->end_row, defined_macro_instance->end_col },
                                    compiler_message_t::pending_diagnose_t{
                                        defined_macro_instance->filename,
                                        make_shared<
                                            const diagnose::diagnose_model_t<
                                                diagnose::lang1::info_symbol_named_defined_here>>(
                                            diagnose::lang1::info_symbol_named_defined_here{
                                                defined_macro_instance->macro_name })},
                                });
                        }
                        // else:
                        //
                        // NOTE: This script has been imported in another macro, and
                        //  the macro define has been inherted, just ignore and skip.
                    }
                    // Recursive import macro define or failed macro, skip.

                    // NOTE: This could also be another macro with the same name encountering the current unfinished macro;
                    // we assume this situation is harmless.

                    // Move & skip identifier
                    consume_forward();

                    if (peek(true)->m_lex_type != lex_type::l_left_curly_braces)
                        produce_lexer_error(lexer::msglevel_t::error, diagnose::lexer::err_here_should_have{ u8"{" });
                    else
                    {
                        consume_forward();

                        size_t scope_count = 1;
                        for (;;)
                        {
                            auto peeked_token_type = peek(true)->m_lex_type;
                            consume_forward();
                            if (peeked_token_type == lex_type::l_left_curly_braces)
                                ++scope_count;
                            else if (peeked_token_type == lex_type::l_right_curly_braces)
                            {
                                if (--scope_count == 0)
                                    break;
                            }
                            else if (peeked_token_type == lex_type::l_eof)
                            {
                                produce_lexer_error(lexer::msglevel_t::error, diagnose::lexer::err_unexpected_eof{});
                                break;
                            }
                        }
                        // Skip macro body.
                    }
                }
                return;
            }
            else if (pragma_name == "line")
            {
                auto* file_name = peek(true);
                if (file_name->m_lex_type != lex_type::l_literal_string)
                {
                    return produce_lexer_error(
                        msglevel_t::error, diagnose::lexer::err_line_need_string_as_path{});
                }
                wo_pstring_t new_shown_file_path = file_name->m_token_text;
                move_forward(true);

                auto* row_no = peek(true);
                if (row_no->m_lex_type != lex_type::l_literal_integer)
                {
                    return produce_lexer_error(
                        msglevel_t::error, diagnose::lexer::err_line_need_integer_as_row{});
                }
                auto new_row_counter = read_from_unsigned_literal(row_no->m_token_text->c_str());
                move_forward(true);

                auto* col_no = peek(true);
                if (col_no->m_lex_type != lex_type::l_literal_integer)
                {
                    return produce_lexer_error(
                        msglevel_t::error, diagnose::lexer::err_line_need_integer_as_col{});
                }
                auto new_col_counter = read_from_unsigned_literal(col_no->m_token_text->c_str());
                consume_forward();

                m_source_path = new_shown_file_path;
                _m_row_counter = static_cast<size_t>(new_row_counter) - 1;
                _m_col_counter = static_cast<size_t>(new_col_counter);
            }
            else
            {
                return produce_lexer_error(
                    msglevel_t::error, diagnose::lexer::err_unknown_pragma_command{ pragma_name.c_str() });
            }
            return;
        }
        case EOF:
        {
            return produce_token(lex_type::l_eof, std::move(token_literal_result));
        }
        case 'F':
        case 'f':
            if (peek_char() == '"')
            {
                (void)read_char();

                if (_m_in_format_string)
                    return produce_lexer_error(msglevel_t::error, diagnose::lexer::err_recursive_format_string_is_invalid{});

                is_format_string_begin = true;
                break;
            }
            [[fallthrough]];
        default:
            if (lexer::lex_isidentbeg(readed_char))
            {
                // l_identifier or key world..
                append_result_char(readed_char);

                int following_ch = peek_char();
                while (lexer::lex_isident(following_ch))
                {
                    append_result_char(read_char());
                    following_ch = peek_char();
                }

                // ATTENTION, SECURE:
                //  Disable macro handler if source_file == nullptr, it's in deserialize.
                //  Processing macros here may lead to arbitrary code execution.
                if (following_ch == '!' && m_source_path.has_value())
                {
                    (void)read_char(); // Eat `!`
                    return produce_token(lex_type::l_macro, std::move(token_literal_result));
                }

                lex_type keyword_type = lexer::lex_is_keyword(token_literal_result);
                if (lex_type::l_error != keyword_type)
                    return produce_token(keyword_type, std::move(token_literal_result));

                return produce_token(lex_type::l_identifier, std::move(token_literal_result));
            }
            else if (lexer::lex_isdigit(readed_char))
            {
                append_result_char(readed_char);

                int base = 10;
                bool is_real = false;
                bool is_handle = false;

                // is digit, return l_literal_integer/l_literal_handle/l_literal_real
                if (readed_char == '0')
                {
                    // it may be OCT DEC HEX
                    switch (int sec_ch = peek_char())
                    {
                    case 'x':
                    case 'X':
                        base = 16;                      // is hex
                        break;
                    case 'b':
                    case 'B':
                        base = 2;                      // is bin
                        break;
                    default:
                        if (lexer::lex_isodigit(sec_ch))
                            base = 8;                   // is oct
                        else
                            base = 10;                  // is dec
                        break;
                    }
                }

                int following_chs;
                do
                {
                    following_chs = peek_char();

                    if (following_chs == '_' || following_chs == '\'')
                    {
                        // this behavior is learn from rust and c++
                        // You can freely use the _/' mark in the number literal, except for the leading mark (0 0x 0b)
                        (void)read_char();
                        continue;
                    }

                    if (base == 10)
                    {
                        if (lexer::lex_isdigit(following_chs))
                            append_result_char(read_char());
                        else if (following_chs == '.')
                        {
                            append_result_char(read_char());
                            if (is_real)
                                return produce_lexer_error(msglevel_t::error, diagnose::lexer::err_unexpected_ch_after_ch{ following_chs });
                            is_real = true;
                        }
                        else if (following_chs == 'H' || following_chs == 'h')
                        {
                            if (is_real)
                                return produce_lexer_error(msglevel_t::error, diagnose::lexer::err_unexpected_ch_after_ch{ following_chs });
                            (void)read_char();
                            is_handle = true;
                            break;
                        }
                        else if (lexer::lex_isalnum(following_chs))
                            return produce_lexer_error(msglevel_t::error, diagnose::lexer::err_illegal_literal{ following_chs });
                        else
                            break;                  // end read
                    }
                    else if (base == 16)
                    {
                        if (lexer::lex_isxdigit(following_chs) || following_chs == 'X' || following_chs == 'x')
                            append_result_char(read_char());
                        else if (following_chs == '.')
                            return produce_lexer_error(msglevel_t::error, diagnose::lexer::err_unexpected_ch_after_ch{ following_chs });
                        else if (following_chs == 'H' || following_chs == 'h')
                        {
                            (void)read_char();
                            is_handle = true;
                            break;
                        }
                        else if (lexer::lex_isalnum(following_chs))
                            return produce_lexer_error(msglevel_t::error, diagnose::lexer::err_illegal_literal{ following_chs });
                        else
                            break;                  // end read
                    }
                    else if (base == 8)
                    {
                        if (lexer::lex_isodigit(following_chs))
                            append_result_char(read_char());
                        else if (following_chs == '.')
                            return produce_lexer_error(msglevel_t::error, diagnose::lexer::err_unexpected_ch_after_ch{ following_chs });
                        else if (following_chs == 'H' || following_chs == 'h')
                        {
                            (void)read_char();
                            is_handle = true;
                            break;
                        }
                        else if (lexer::lex_isalnum(following_chs))
                            return produce_lexer_error(msglevel_t::error, diagnose::lexer::err_illegal_literal{ following_chs });
                        else
                            break;                  // end read
                    }
                    else if (base == 2)
                    {
                        if (following_chs == '1' || following_chs == '0' || following_chs == 'B' || following_chs == 'b')
                            append_result_char(read_char());
                        else if (following_chs == '.')
                            return produce_lexer_error(msglevel_t::error, diagnose::lexer::err_unexpected_ch_after_ch{ following_chs });
                        else if (following_chs == 'H' || following_chs == 'b')
                        {
                            (void)read_char();
                            is_handle = true;
                        }
                        else if (lexer::lex_isalnum(following_chs))
                            return produce_lexer_error(msglevel_t::error, diagnose::lexer::err_illegal_literal{ following_chs });
                        else
                            break;                  // end read
                    }
                    else
                        return produce_lexer_error(msglevel_t::error, diagnose::lexer::err_lexer_err_unknown_num_base{});

                } while (true);

                // end reading, decide which type to return;
                wo_assert(!(is_real && is_handle));

                if (is_real)
                    return produce_token(lex_type::l_literal_real, std::move(token_literal_result));
                if (is_handle)
                    return produce_token(lex_type::l_literal_handle, std::move(token_literal_result));
                return produce_token(lex_type::l_literal_integer, std::move(token_literal_result));


            } // l_literal_integer/l_literal_handle/l_literal_real end
            else if (lexer::lex_isoperatorch(readed_char))
            {
            checking_valid_operator:
                append_result_char(readed_char);
                lex_type operator_type = lexer::lex_is_valid_operator(token_literal_result);

                int following_ch;
                do
                {
                    following_ch = peek_char();

                    if (!lexer::lex_isoperatorch(following_ch))
                        break;

                    // Probe a longer operator by appending in-place, then
                    // retract on miss. This avoids allocating a temporary
                    // std::string (and re-hashing it) for every operator char.
                    token_literal_result.push_back(static_cast<char>(following_ch));
                    lex_type tmp_op_type = lexer::lex_is_valid_operator(token_literal_result);

                    if (tmp_op_type != lex_type::l_error)
                    {
                        // maxim eat! The char is already appended; just consume it.
                        operator_type = tmp_op_type;
                        (void)read_char();
                    }
                    else
                    {
                        token_literal_result.pop_back();

                        if (operator_type == lex_type::l_error)
                        {
                            // Neither the accumulated chars nor the
                            // extended probe form a valid operator.
                            // Break to report an unknown operator,
                            // otherwise this retries the same peeked
                            // character forever.
                            break;
                        }
                        else // is already a operator ready, return it.
                            break;
                    }

                } while (true);

                if (operator_type == lex_type::l_error)
                    return produce_lexer_error(msglevel_t::error, diagnose::lexer::err_unknown_operator_str{ token_literal_result.c_str() });

                return produce_token(operator_type, std::move(token_literal_result));
            }
            else
            {
                append_result_char(readed_char);
                return produce_token(lex_type::l_unknown_token, std::move(token_literal_result));
            }
        }

        wo_assert(is_format_string_begin || is_format_string_middle);
        (void)is_format_string_middle;

        // Is f"..."
        int following_ch;
        while (true)
        {
            following_ch = read_char();
            if (following_ch == '"')
            {
                if (is_format_string_begin)
                    return produce_token(lex_type::l_literal_string, std::move(token_literal_result));
                else
                {
                    _m_in_format_string = false;
                    return produce_token(lex_type::l_format_string_end, std::move(token_literal_result));
                }
            }
            if (following_ch == '{')
            {
                _m_curry_count_in_format_string = 0;
                _m_in_format_string = true;

                if (is_format_string_begin)
                    return produce_token(lex_type::l_format_string_begin, std::move(token_literal_result));
                else
                    return produce_token(lex_type::l_format_string, std::move(token_literal_result));
            }
            if (following_ch != EOF && following_ch != '\n')
            {
                if (following_ch == '\\')
                {
                    // Escape character
                    int escape_ch = read_char();
                    switch (escape_ch)
                    {
                    case '\'':
                    case '"':
                    case '?':
                    case '\\':
                    case '{':
                    case '}':
                        append_result_char(escape_ch); break;
                    case 'a':
                        append_result_char('\a'); break;
                    case 'b':
                        append_result_char('\b'); break;
                    case 'f':
                        append_result_char('\f'); break;
                    case 'n':
                        append_result_char('\n'); break;
                    case 'r':
                        append_result_char('\r'); break;
                    case 't':
                        append_result_char('\t'); break;
                    case 'v':
                        append_result_char('\v'); break;
                    case '0': case '1': case '2': case '3':
                    case '4': case '5': case '6': case '7':
                    {
                        // oct 1byte
                        int oct_ascii = escape_ch - '0';
                        for (int i = 0; i < 2; i++)
                        {
                            if (lexer::lex_isodigit(peek_char()))
                            {
                                oct_ascii *= 8;
                                oct_ascii += lexer::lex_hextonum(read_char());
                            }
                            else
                                break;
                        }
                        append_result_char(oct_ascii);
                        break;
                    }
                    case 'x':
                    {
                        // hex 1byte
                        int hex_ascii = 0;
                        for (int i = 0; i < 2; i++)
                        {
                            if (lexer::lex_isxdigit(peek_char()))
                            {
                                hex_ascii *= 16;
                                hex_ascii += lexer::lex_hextonum(read_char());
                            }
                            else if (i == 0)
                                goto str_escape_sequences_fail_in_format_begin;
                            else
                                break;
                        }
                        append_result_char(hex_ascii);
                        break;
                    }
                    case 'u':
                    {
                        // hex 1byte
                        char16_t hex_ascii[WOORT_UTF16MAXLEN] = {};
                        for (int i = 0; i < 4; i++)
                        {
                            if (lexer::lex_isxdigit(peek_char()))
                            {
                                hex_ascii[0] *= 16;
                                hex_ascii[0] += static_cast<char16_t>(lexer::lex_hextonum(read_char()));
                            }
                            else if (i == 0)
                                goto str_escape_sequences_fail_in_format_begin;
                            else
                                break;
                        }

                        size_t u16_count = 1;
                        if (woort_u16hisurrogate(hex_ascii[0]))
                        {
                            if (read_char() != '\\'
                                || read_char() != 'u')
                                // Should be a surrogate pair.
                                goto str_escape_sequences_fail_in_format_begin;

                            for (int i = 0; i < 4; i++)
                            {
                                if (lexer::lex_isxdigit(peek_char()))
                                {
                                    hex_ascii[1] *= 16;
                                    hex_ascii[1] += static_cast<char16_t>(lexer::lex_hextonum(read_char()));
                                }
                                else if (i == 0)
                                    goto str_escape_sequences_fail_in_format_begin;
                                else
                                    break;
                            }
                            u16_count = 2;
                        }

                        char u8buf[WOORT_UTF8MAXLEN] = {};
                        size_t u8len;

                        if (u16_count != woort_u16exractu8(hex_ascii, u16_count, u8buf, &u8len))
                            goto str_escape_sequences_fail_in_format_begin;

                        append_result_char_serial(u8buf, u8len);
                        break;
                    }
                    default:
                    str_escape_sequences_fail_in_format_begin:
                        return produce_lexer_error(
                            msglevel_t::error, diagnose::lexer::err_unknown_escseq_begin_with_ch{ escape_ch });
                    }
                }
                else
                    append_result_char(following_ch);
            }
            else
                return produce_lexer_error(
                    msglevel_t::error, diagnose::lexer::err_unexpected_eol_in_string{});
        }

        // Cannot be here.
        wo_error("Cannot be here.");
    }
    bool lexer::try_handle_macro(wo_pstring_t macro_name)
    {
        size_t macro_pre_begin_row = _m_this_token_pre_begin_row;
        size_t macro_pre_begin_col = _m_this_token_pre_begin_col;
        const size_t macro_begin_row = _m_this_token_begin_row;
        const size_t macro_begin_col = _m_this_token_begin_col;

        auto fnd = m_shared_context->m_declared_macro_list.find(macro_name);
        if (fnd == m_shared_context->m_declared_macro_list.end()
            || !fnd->second.has_value())
        {
            // Unfound macro.
            produce_token(lex_type::l_macro, string(*macro_name));
            return false;
        }

        auto& macro_instance = fnd->second.value();

        auto shared_vm_may_null = m_shared_context->get_or_create_macro_vm();
        if (!shared_vm_may_null.has_value())
        {
            produce_lexer_error(msglevel_t::error,
                diagnose::lexer::err_failed_to_run_macro_controlor{
                macro_instance->macro_name.c_str(),
                WO_MSG_STACK_OVERFLOW });

            m_shared_context->drop_macro_vm_and_code_env();
            return false;
        }

        woort_vm* const shared_vm = shared_vm_may_null.value();
        woort_vm* const last =
            woort_vm_swap(shared_vm);

        woort_value s;
        if (!woort_push_reserve(2, &s))
        {
            (void)woort_vm_swap(last);

            produce_lexer_error(msglevel_t::error,
                diagnose::lexer::err_failed_to_run_macro_controlor{
                macro_instance->macro_name.c_str(),
                WO_MSG_STACK_OVERFLOW });

            m_shared_context->drop_macro_vm_and_code_env();

            return false;
        }

#if WO_ENABLE_RUNTIME_CHECK
        auto found =
#else
        (void)
#endif
            woort_load_extern_const(
                s + 1,
                macro_instance->_macro_codes.value(),
                "macro_entry");


#if WO_ENABLE_RUNTIME_CHECK
        wo_assert(found);
#endif
        woort_set_pointer(s + 0, this);
        if (woort_invoke(s + 0, s + 1) != WOORT_VM_CALL_STATUS_NORMAL)
        {
            produce_lexer_error(msglevel_t::error,
                diagnose::lexer::err_failed_to_run_macro_controlor{
                macro_instance->macro_name.c_str(),
                woort_vm_get_runtime_error(shared_vm) });

            (void)woort_vm_swap(last);

            m_shared_context->drop_macro_vm();
            return false;
        }
        else
        {
            // String pool is available during compiling.
            // We can use it directly.
            wo_pstring_t result_content_vfile =
                wstring_pool::get_pstr(
                    string(WOORT_VFS_SCHEME) +
                    m_shared_context->register_temp_virtual_file(
                        woort_string(s + 0)));

            lexer tmp_lex(
                this, // We can generate macro define by macro result.
                result_content_vfile,
                make_unique<istringstream>(
                    woort_string(s + 0)),
                nullopt,
                get_debug_level());

            woort_pop(2);
            (void)woort_vm_swap(last);

            tmp_lex.begin_trying_block();

            queue<peeked_token_t> origin_peeked_queue;
            origin_peeked_queue.swap(_m_peeked_tokens);

            size_t macro_end_row = _m_row_counter;
            size_t macro_end_col = _m_col_counter;
            if (!origin_peeked_queue.empty())
            {
                const auto& first_token = origin_peeked_queue.front();
                macro_end_row = first_token.m_token_begin[2];
                macro_end_col = first_token.m_token_begin[3];
            }

            for (;;)
            {
                auto* token_instance = tmp_lex.peek(true);

                if (token_instance->m_lex_type == lex_type::l_error
                    || token_instance->m_lex_type == lex_type::l_eof)
                    break;

                auto& token = _m_peeked_tokens.emplace(std::move(*token_instance));
                token.m_token_begin[0] = macro_begin_row;
                token.m_token_begin[1] = macro_begin_col;
                token.m_token_begin[2] = macro_pre_begin_row;
                token.m_token_begin[3] = macro_pre_begin_col;
                token.m_token_end[0] = macro_end_row;
                token.m_token_end[1] = macro_end_col;

                // Update the `pre location` for correct token location in macro results.
                macro_pre_begin_row = macro_end_row;
                macro_pre_begin_col = macro_end_col;

                tmp_lex.move_forward(true);
            }

            while (!origin_peeked_queue.empty())
            {
                _m_peeked_tokens.emplace(std::move(origin_peeked_queue.front()));
                origin_peeked_queue.pop();
            }

            auto& current_error_frame = tmp_lex.get_current_error_frame();
            if (!current_error_frame.empty())
            {
                auto lexer_error_frame = std::move(current_error_frame);
                tmp_lex.end_trying_block();

                produce_lexer_error(msglevel_t::error, diagnose::lexer::err_invalid_token_macro_controlor{
                    macro_instance->macro_name.c_str() });

                for (auto& error_message : lexer_error_frame)
                {
                    auto layer = error_message.m_layer;
                    record_message(std::move(error_message)).m_layer = layer;
                }

                // ATTENTION: Virtual file not been removed here, memory may leak.
                return false;
            }
            else
                tmp_lex.end_trying_block();
        }
        return true;
    }
    void lexer::drop_source_stream_for_lspv2()
    {
        m_source_stream.reset();
    }
    const lexer::declared_macro_map_t& lexer::get_defined_macros_for_lspv2()
    {
        return m_shared_context->m_declared_macro_list;
    }
}