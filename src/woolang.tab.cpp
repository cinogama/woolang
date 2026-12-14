/*
 * Compilation unit for the byacc-generated parser (woolang.tab.inc).
 *
 * byacc emits the tables and yyparse() at global scope; including the
 * generated file inside namespace wo::parser gives them the same scope as
 * the declarations in wo_lang_parser.hpp, so the skeleton's calls to
 * yylex/yyerror resolve to wo::parser::yylex / wo::parser::yyerror.
 *
 * The standard headers are included here first: the generated skeleton
 * includes <stdlib.h>/<string.h> (and <stdio.h> under YYDEBUG) itself, and
 * those nested includes must be no-ops inside the namespace. For the same
 * reason the grammar's prologue, which lands inside that namespace too, only
 * includes wo_lang_ast_builder.hpp: this file has included it first.
 */
#include "wo_lang_ast_builder.hpp"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace wo
{
namespace parser
{
#include "woolang.tab.inc"

    struct replaced_parse_t
    {
        context* parent;
        YYSTACKDATA stacks;
        int lookahead;
        value lookahead_value;
        int error_flag;
        int error_count;

        replaced_parse_t(
            context* parent_ctx,
            const YYSTACKDATA& saved_stacks,
            int saved_lookahead,
            const value& saved_lookahead_value,
            int saved_error_flag,
            int saved_error_count)
            : parent(parent_ctx)
            , stacks(saved_stacks)
            , lookahead(saved_lookahead)
            , lookahead_value(saved_lookahead_value)
            , error_flag(saved_error_flag)
            , error_count(saved_error_count)
        {
        }
    };

    void release_replaced_parse(replaced_parse_t* replaced)
    {
        delete replaced;
    }

    context* enter_nested_parse(
        context* ctx, yy_stackdata* stacks, int* lookahead, value* lookahead_value,
        int* error_flag, int* error_count)
    {
        wo_assert(ctx->pending_import.has_value());

        auto request = std::move(ctx->pending_import.value());
        ctx->pending_import.reset();

        auto* nested = new context(std::move(request.source));
        nested->replaced.reset(new replaced_parse_t(
            ctx, *stacks, *lookahead, *lookahead_value, *error_flag, *error_count));
        nested->imported_path = request.path;
        nested->export_imports = request.export_imports;

        /* Zero the stacks and reset yyparse's locals for a fresh parse; the
         * hook immediately follows with YYINITSTACK(). */
        memset(stacks, 0, sizeof(*stacks));
        *lookahead = YYEMPTY;
        *lookahead_value = value{};
        *error_flag = 0;
        *error_count = 0;

        return nested;
    }

    bool leave_nested_parse(
        context*& ctx, yy_stackdata* stacks, int* lookahead, value* lookahead_value,
        int* error_flag, int* error_count, int* state, bool aborted)
    {
        if (!ctx->replaced)
            return false;

        /* Free the nested parse's own stacks before restoring the parent's. */
        yyfreestack(stacks);

        /* Finalize the nested parse while its lexer is still alive. */
        std::optional<ast::AstBase*> imported_ast = aborted
            ? std::nullopt
            : finish_parse(*ctx);

        auto saved = std::move(ctx->replaced);
        wo_pstring_t imported_path = ctx->imported_path;
        bool export_imports = ctx->export_imports;

        /* Drop the nested context (closing its lexer and file stream) before
         * resuming the parent parse. */
        delete ctx;

        context* parent = saved->parent;
        *stacks = saved->stacks;
        *lookahead = saved->lookahead;
        *lookahead_value = saved->lookahead_value;
        *error_flag = saved->error_flag;
        *error_count = saved->error_count;
        *state = *stacks->s_mark;
        ctx = parent;

        if (imported_ast.has_value())
        {
            parent->lex.import_ast_tree(imported_ast.value());
            parent->lex.record_import_relationship(imported_path, export_imports);
        }
        else
        {
            /* Fail the parent's `import` reduction the same way a failing
             * build function does in located(ctx, ..., nullopt): mark the
             * parent errored and replace its top value slot with ABSENT. */
            parent->has_error_node = true;
            *stacks->l_mark = detail::nothing_at(detail::lookahead_end(*parent));
        }

        return true;
    }
}
}
