#include <hegadb/plaintext_query_engine/Execute.h>
#include <hegadb/plaintext_query_engine/StatusMacros.h>

#include <cstddef>

namespace hegadb::plaintext {

namespace {

// Everything except close(), so the PQE_ macros can return early.
Result<Table> run(Operator& root)
{
    PQE_RETURN_IF_ERROR(root.open());
    Table result("result", root.outputSchema());
    while (true) {
        PQE_ASSIGN_OR_RETURN(auto batch, root.next());
        if (!batch.has_value())
            return result;
        for (std::size_t r = 0; r < batch->rows.rowCount(); r++)
            PQE_RETURN_IF_ERROR(result.appendRow(batch->rows.row(r)));
    }
}

}

Result<Table> execute(Operator& root)
{
    Result<Table> result = run(root);
    root.close();
    return result;
}

}
