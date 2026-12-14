#include "wo_afx.hpp"

#include "wo_lang_parser.hpp"

#ifndef WO_DISABLE_COMPILER

namespace wo
{
    using namespace ast;
    using namespace std;
namespace parser
{
    namespace
    {
        /* Gives `result` the span of the RHS values: from where the first one
         * starts to just past the last token among them. An empty rule starts
         * at the lookahead. */
        void set_span(context& ctx, value& result, const value* rhs, size_t rhs_count)
        {
            result.has_token = false;

            if (rhs_count != 0)
            {
                result.begin = rhs[0].begin;
                for (size_t i = 0; i < rhs_count; ++i)
                {
                    if (rhs[i].has_token)
                    {
                        result.has_token = true;
                        result.end = rhs[i].end;
                    }
                }
            }
            else
                result.begin = detail::lookahead_begin(ctx);

            if (!result.has_token)
                result.end = result.begin;
        }

        /* A node that has no location yet takes the span of `result`. */
        void locate_node(context& ctx, const value& result)
        {
            ast::AstBase* node = result.ast;
            if (node->source_location.source_file != nullptr)
                return;

            node->source_location.begin_at = ast::AstBase::location_t{
                result.begin.row_no, result.begin.col_no };
            node->source_location.end_at = ast::AstBase::location_t{
                result.end.row_no, result.end.col_no };
            node->source_location.source_file = ctx.lex.get_source_path();
            node->source_location.source_group = ctx.lex.get_source_group();
        }
    }

    value located(context& ctx, const value* rhs, size_t rhs_count, ast::AstBase* built)
    {
        value result{};
        result.kind = slot_kind::NODE;
        result.ast = built;

        set_span(ctx, result, rhs, rhs_count);
        locate_node(ctx, result);
        return result;
    }

    value located(
        context& ctx, const value* rhs, size_t rhs_count,
        const std::optional<ast::AstBase*>& built)
    {
        if (!built)
        {
            ctx.has_error_node = true;
            return detail::nothing_at(detail::lookahead_end(ctx));
        }

        return located(ctx, rhs, rhs_count, built.value());
    }

    value located(context& ctx, const value* rhs, size_t rhs_count, no_node)
    {
        value result = detail::nothing_at(source_info{});
        set_span(ctx, result, rhs, rhs_count);
        return result;
    }

    value located(context& ctx, const value* rhs, size_t rhs_count, passed yield)
    {
        value result = yield.slot;
        set_span(ctx, result, rhs, rhs_count);

        // A node of a rule with more than one symbol takes the whole rule.
        if (rhs_count > 1 && result.kind == slot_kind::NODE)
            result.ast->source_location.source_file = nullptr;

        if (result.kind == slot_kind::NODE)
            locate_node(ctx, result);

        return result;
    }

    value located(context& ctx, const value* rhs, size_t rhs_count, kept yield)
    {
        value result = yield.slot;
        set_span(ctx, result, rhs, rhs_count);

        if (result.kind == slot_kind::NODE)
            locate_node(ctx, result);

        return result;
    }

    std::optional<ast::AstBase*> reject_token(lexer& lex, wo_pstring_t text)
    {
        (void)lex.record_parser_error(
            lexer::msglevel_t::error,
            diagnose::lexer::err_unexpected_token{ text->c_str() });
        return std::nullopt;
    }

    ast::AstList* empty_list()
    {
        return new ast::AstList();
    }

    context::context(lexer& lex_instance, std::optional<bool*> out_is_incomplete_flag)
        : lex(lex_instance)
        , out_is_incomplete(out_is_incomplete_flag)
        , has_error_node(false)
        , source_is_empty(false)
        , at_eof(false)
        , lookahead_valid(false)
        , lookahead{}
        , result{}
        , result_valid(false)
        , pending_import(nullopt)
        , owned_source()
        , replaced(nullptr, &release_replaced_parse)
        , imported_path(nullptr)
        , export_imports(false)
    {
    }

    context::context(unique_ptr<lexer> source)
        : lex(*source)
        , out_is_incomplete(nullopt)
        , has_error_node(false)
        , source_is_empty(false)
        , at_eof(false)
        , lookahead_valid(false)
        , lookahead{}
        , result{}
        , result_valid(false)
        , pending_import(nullopt)
        , owned_source(std::move(source))
        , replaced(nullptr, &release_replaced_parse)
        , imported_path(nullptr)
        , export_imports(false)
    {
    }

    context::~context() = default;

    optional<ast::AstBase*> parse_program(lexer& lex, optional<bool*> out_is_incomplete)
    {
        context ctx(lex, out_is_incomplete);

        // The parses of imported sources run between the parser's steps, in
        // place of this one, and have all ended here.
        if (yyparse(&ctx) != 0)
            return nullopt;

        return finish_parse(ctx);
    }

    optional<ast::AstBase*> finish_parse(context& ctx)
    {
        if (!ctx.result_valid || ctx.lex.has_error())
            return nullopt;

        if (ctx.result.kind == slot_kind::NODE)
            return ctx.lex.merge_imported_ast_trees(ctx.result.ast);

        if (ctx.source_is_empty)
        {
            if (ctx.out_is_incomplete.has_value())
                *ctx.out_is_incomplete.value() = true;
            else
                (void)ctx.lex.record_parser_error(
                    lexer::msglevel_t::error,
                    diagnose::lexer::err_source_cannot_be_empty{});
        }

        return nullopt;
    }

    int yylex(parser::value* yylval, parser::context* ctx)
    {
        using namespace wo;

        for (;;)
        {
            lexer::peeked_token_t* peeked = ctx->lex.peek(true);
            wo_assert(peeked != nullptr);

            if (peeked->m_lex_type == lex_type::l_error)
            {
                ctx->lex.move_forward(true);
                continue;
            }

            ctx->lookahead = *peeked;
            ctx->lookahead_valid = true;

            *yylval = value::of_token(
                peeked->m_lex_type,
                peeked->m_token_text,
                source_info{ peeked->m_token_begin[0], peeked->m_token_begin[1] },
                source_info{ peeked->m_token_end[0], peeked->m_token_end[1] });

            if (peeked->m_lex_type == lex_type::l_eof)
            {
                ctx->at_eof = true;
                return 0;
            }

            int token_code = static_cast<int>(peeked->m_lex_type) + 300;
            ctx->lex.move_forward(true);
            return token_code;
        }
    }

    void yyerror(parser::context* ctx, const char* s)
    {
        using namespace wo;

        (void)s;

        if (!ctx->lookahead_valid)
            return;

        const lexer::peeked_token_t& tk = ctx->lookahead;
        const char* text = (tk.m_token_text != nullptr)
            ? tk.m_token_text->c_str()
            : "";

        if (tk.m_lex_type == lex_type::l_eof)
        {
            if (ctx->out_is_incomplete.has_value())
            {
                *ctx->out_is_incomplete.value() = true;
                return;
            }

            ctx->lex.record_diagnose(
                lexer::msglevel_t::error,
                tk.m_token_begin[0],
                tk.m_token_begin[1],
                tk.m_token_end[0],
                tk.m_token_end[1],
                ctx->lex.get_source_path(),
                diagnose::lexer::err_unexpected_eof{});
            return;
        }

        if (tk.m_lex_type == lex_type::l_macro)
        {
            ctx->lex.record_diagnose(
                lexer::msglevel_t::error,
                tk.m_token_begin[0],
                tk.m_token_begin[1],
                tk.m_token_end[0],
                tk.m_token_end[1],
                ctx->lex.get_source_path(),
                diagnose::parser::err_unknown_macro_named{ text });
            return;
        }

        ctx->lex.record_diagnose(
            lexer::msglevel_t::error,
            tk.m_token_begin[0],
            tk.m_token_begin[1],
            tk.m_token_end[0],
            tk.m_token_end[1],
            ctx->lex.get_source_path(),
            diagnose::lexer::err_unexpected_token{ text });
    }
}
#endif
}
