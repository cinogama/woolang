#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <type_traits>
#include <vector>

#include "wo_ast_base.hpp"

#ifndef WO_DISABLE_COMPILER
namespace wo
{
namespace parser
{
    struct source_info
    {
        size_t row_no;
        size_t col_no;
    };

    enum class slot_kind : uint8_t
    {
        ABSENT,
        TOKEN,
        NODE,
    };

    namespace detail
    {
        /* The node cast the typed views share. */
        template<typename T>
        T* element(ast::AstBase* node)
        {
            static_assert(std::is_base_of_v<ast::AstBase, T>);

            wo_assert(
                dynamic_cast<T*>(node) != nullptr,
                "The grammar hands a node of the wrong type to this build function.");
            return static_cast<T*>(node);
        }
    }

    /* Semantic value carried by the byacc parser stack.
     *
     * This deliberately stays a trivial aggregate: byacc's C skeleton copies
     * stack entries with memcpy/memset, which is only well-defined for
     * trivially copyable types. A slot carries exactly one of
     *   - an AST node,
     *   - a token (its type and text),
     *   - nothing: an optional construct that was not written, or a rule
     *     that yields no node.
     * Which one a nonterminal carries is fixed by the grammar; the typed views
     * below hand it to the build functions called from woolang.y. */
    struct value
    {
        using node_t = ast::AstBase;

        slot_kind kind;

        /* Location bookkeeping: the span of this slot ends at a real token. */
        bool has_token;

        node_t* ast;
        lex_type tok_type;
        wo_pstring_t tok_identifier;

        /* Source span of this value: `begin` is where its first RHS symbol
         * starts, `end` just past its last token (a token's own end for
         * terminals, forwarded from the RHS for nonterminals).  The old
         * LR(1) driver read a node's end from the lookahead token's
         * pre-begin, i.e. from the end of the token before it; byacc may
         * perform default reductions without reading a lookahead, so the
         * value carries it forward instead. */
        source_info begin;
        source_info end;

        /* A token as read by yylex. */
        static value of_token(
            lex_type type,
            wo_pstring_t text,
            const source_info& begin_at,
            const source_info& end_at)
        {
            value result{};
            result.kind = slot_kind::TOKEN;
            result.has_token = true;
            result.tok_type = type;
            result.tok_identifier = text;
            result.begin = begin_at;
            result.end = end_at;
            return result;
        }

        bool is_absent() const
        {
            return kind == slot_kind::ABSENT;
        }

        /* Text of a token slot. */
        wo_pstring_t text() const
        {
            wo_assert(
                kind == slot_kind::TOKEN && tok_identifier != nullptr,
                "The grammar hands a slot that is not a token where a token is expected.");
            return tok_identifier;
        }

        /* Text of an identifier. */
        wo_pstring_t identifier() const
        {
            wo_assert(
                tok_type == lex_type::l_identifier,
                "The grammar hands a token that is not an identifier where an identifier is expected.");
            return text();
        }

        /* The node of this slot, which must be a T. */
        template<typename T = node_t>
        T* as() const
        {
            wo_assert(
                kind == slot_kind::NODE,
                "The grammar hands a slot that carries no node where one is expected.");
            return detail::element<T>(ast);
        }

        /* The node of this slot, or nullopt when the construct was not written. */
        template<typename T = node_t>
        std::optional<T*> maybe() const
        {
            if (is_absent())
                return std::nullopt;

            return as<T>();
        }
    };

    /* yyparse's two stacks; defined by the generated parser. */
    struct yy_stackdata;

    /* The parse a nested one runs in place of: its context, and the state
     * yyparse resumes it with. Defined next to the generated parser. */
    struct replaced_parse_t;
    void release_replaced_parse(replaced_parse_t* replaced);

    /* The parse of one source, as the grammar and the generated parser see
     * it through `ctx`. */
    struct context
    {
        lexer& lex;
        std::optional<bool*> out_is_incomplete;

        /* The parse parse_program starts, of a lexer its caller owns. */
        context(lexer& lex_instance, std::optional<bool*> out_is_incomplete_flag);

        /* The parse of an imported source, run in place of another by
         * enter_nested_parse; it owns the lexer. */
        explicit context(std::unique_ptr<lexer> source);
        ~context();

        context(const context&) = delete;
        context(context&&) = delete;
        context& operator=(const context&) = delete;
        context& operator=(context&&) = delete;

        /* Set once a build function has failed. The parse goes on to find
         * further syntax errors, but no build function is invoked any more. */
        bool has_error_node;

        /* The source contained neither a paragraph nor an expression. */
        bool source_is_empty;

        bool at_eof;
        bool lookahead_valid;
        lexer::peeked_token_t lookahead;

        value result;
        bool result_valid;

        /* An `import` of a source that is not linked in yet, waiting between
         * two parser steps to be parsed in this parse's place. */
        struct import_request_t
        {
            std::unique_ptr<lexer> source;
            wo_pstring_t path;
            bool export_imports;
        };
        std::optional<import_request_t> pending_import;

        /* The lexer of the imported source this is the parse of. */
        std::unique_ptr<lexer> owned_source;

        /* The parse this one runs in place of, and the import that asked for
         * this one. Empty for the parse parse_program started. */
        std::unique_ptr<replaced_parse_t, void (*)(replaced_parse_t*)> replaced;
        wo_pstring_t imported_path;
        bool export_imports;
    };

    /* Ends a parse that accepted: its tree preceded by those of the sources it
     * linked in, or nullopt once the parse is found to have failed. This is
     * also where the REPL learns that its input is incomplete. */
    std::optional<ast::AstBase*> finish_parse(context& ctx);

    /* `import` nests a parse without nesting yyparse (the YYNEST_* hooks in
     * woolang.y). What yyparse swaps is its own state: the stacks, the
     * look-ahead, and the error recovery, handed over through the pointers. */

    /* The parse of `ctx` has reduced `import` of a source not linked in yet
     * (pending_import): that source is parsed in its place. The state given
     * is kept with the new parse, and the stacks are left zeroed for the
     * parser's YYINITSTACK. Returns the context of the new parse. */
    context* enter_nested_parse(
        context* ctx, yy_stackdata* stacks, int* lookahead, value* lookahead_value,
        int* error_flag, int* error_count);

    /* Ends the parse of `ctx` when it runs in place of another, which takes
     * its tree, or fails its `import` when the parse failed, and resumes with
     * its state given back. Returns false when there is no such parse: the
     * parse is the one parse_program started. */
    bool leave_nested_parse(
        context*& ctx, yy_stackdata* stacks, int* lookahead, value* lookahead_value,
        int* error_flag, int* error_count, int* state, bool aborted);

    namespace detail
    {
        /* A slot that carries nothing, located at `at`. */
        inline value nothing_at(const source_info& at)
        {
            value result{};
            result.kind = slot_kind::ABSENT;
            result.begin = at;
            result.end = at;
            return result;
        }

        /* Where the lookahead begins, which is where an empty rule is deemed
         * to be; byacc need not have read one. */
        inline source_info lookahead_begin(const context& ctx)
        {
            if (ctx.lookahead_valid)
                return source_info{
                    ctx.lookahead.m_token_begin[0],
                    ctx.lookahead.m_token_begin[1] };
            return source_info{};
        }

        inline source_info lookahead_end(const context& ctx)
        {
            if (ctx.lookahead_valid)
                return source_info{
                    ctx.lookahead.m_token_end[0],
                    ctx.lookahead.m_token_end[1] };
            return source_info{};
        }

        /* A node that is collected into a list: an absent slot or an empty
         * statement contributes nothing. */
        inline ast::AstBase* collected(const value& slot)
        {
            if (slot.kind != slot_kind::NODE
                || slot.ast->node_type == ast::AstBase::AST_EMPTY)
                return nullptr;
            return slot.ast;
        }
    }

    /* Gives the rule its result: a built node is located at the rule's span,
     * anything else only records that span. `rhs` are the `yym` values that
     * end at the top of the parser's value stack (see REDUCE in woolang.y);
     * they stay valid across the build. */
    value located(
        context& ctx, const value* rhs, size_t rhs_count, ast::AstBase* built);

    /* The same for a build that may fail: nullopt once it has recorded its
     * diagnostic. */
    value located(
        context& ctx, const value* rhs, size_t rhs_count,
        const std::optional<ast::AstBase*>& built);

    /* What a rule yields when it is not a new node. */
    struct no_node {};
    struct passed { const value& slot; };  /* takes the whole rule's span */
    struct kept { const value& slot; };    /* keeps the span it was built with */

    value located(context& ctx, const value* rhs, size_t rhs_count, no_node);
    value located(context& ctx, const value* rhs, size_t rhs_count, passed yield);
    value located(context& ctx, const value* rhs, size_t rhs_count, kept yield);

    template<typename Build>
    value reduce(context& ctx, const value* rhs, size_t rhs_count, Build&& build)
    {
        if (ctx.has_error_node)
            return detail::nothing_at(detail::lookahead_end(ctx));

        return located(ctx, rhs, rhs_count, build());
    }

    /* A token that can neither begin a paragraph nor be an expression. */
    std::optional<ast::AstBase*> reject_token(lexer& lex, wo_pstring_t text);

    /* Homogeneous lists travel on the parser stack as AstList nodes, since a
     * slot cannot hold a container. T names the element type the list is
     * declared with in woolang.y; an element that is not a T fails the
     * assertion. A list is read once, by items<T>(). */
    ast::AstList* empty_list();

    template<typename T = ast::AstBase>
    ast::AstList* list_of(const value& first)
    {
        auto* list = new ast::AstList();
        if (auto* node = detail::collected(first))
            list->m_list.push_back(detail::element<T>(node));
        return list;
    }

    /* Appends `item` to `list` unless it carries nothing. */
    template<typename T = ast::AstBase>
    ast::AstList* appended(const value& list, const value& item)
    {
        auto* result = list.as<ast::AstList>();
        if (auto* node = detail::collected(item))
            result->m_list.push_back(detail::element<T>(node));

        // Update source location.
        result->source_location.source_file = nullptr;
        return result;
    }

    /* Inserts `item` at the front of `list` unless it carries nothing. */
    template<typename T = ast::AstBase>
    ast::AstList* prepended(const value& item, const value& list)
    {
        auto* result = list.as<ast::AstList>();
        if (auto* node = detail::collected(item))
            result->m_list.insert(result->m_list.begin(), detail::element<T>(node));

        // Update source location.
        result->source_location.source_file = nullptr;
        return result;
    }

    template<typename T = ast::AstBase>
    std::vector<T*> items(const value& list)
    {
        auto* node_list = list.as<ast::AstList>();
        std::vector<T*> result;
        result.reserve(node_list->m_list.size());
        for (auto* node : node_list->m_list)
            result.push_back(detail::element<T>(node));
        return result;
    }

    /* items<T>() of a list that need not have been written. */
    template<typename T = ast::AstBase>
    std::optional<std::vector<T*>> maybe_items(const value& list)
    {
        if (list.is_absent())
            return std::nullopt;

        return items<T>(list);
    }

    /* yyparse is emitted by byacc into woolang.tab.inc, which
     * woolang.tab.cpp includes inside namespace wo::parser; yylex and
     * yyerror are defined in wo_lang_parser.cpp. */
    int yyparse(context* ctx);
    int yylex(value* yylval, context* ctx);
    void yyerror(context* ctx, const char* s);

    std::optional<ast::AstBase*> parse_program(
        lexer& lex,
        std::optional<bool*> out_is_incomplete = std::nullopt);
}
#endif
}
