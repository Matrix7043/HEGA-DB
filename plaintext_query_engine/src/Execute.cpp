#include <hegadb/plaintext_query_engine/Execute.h>
#include <hegadb/plaintext_query_engine/StatusMacros.h>

#include <cstddef>

namespace hegadb::plaintext {

Result<Table> execute(Operator& root)
{
    auto openStatus = root.open();
    if (!openStatus.ok()) {
        root.close();
        return openStatus;
    }

    Table result("result", root.outputSchema());

    while (true) {

        auto batchR = root.next();
        if (!batchR.ok()) {
            root.close();
            return batchR.status();
        }

        auto batch = std::move(batchR.value());

        if (batch.has_value()) {
            for (std::size_t row = 0; row < batch->sourceRows.size(); row++) {
                auto appendStatus = result.appendRow(batch->rows.row(row));
                if (!appendStatus.ok()) {
                    root.close();
                    return appendStatus;
                }
            }
        } else {
            root.close();
            return result;
        }
    }
}

}
