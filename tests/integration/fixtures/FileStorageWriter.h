#ifndef HEGADB_TEST_FIXTURES_FILE_STORAGE_WRITER_H
#define HEGADB_TEST_FIXTURES_FILE_STORAGE_WRITER_H

#include <hegadb/catalog/TableSchema.h>
#include <hegadb/crypto/OpenFHECiphertext.h>
#include <hegadb/types/DataType.h>
#include <hegadb/server/storage/SegmentWriter.h>
#include <hegadb/server/storage/TableManifest.h>
#include <hegadb/server/storage/StorageFormat.h>

#include <string>
#include <vector>

namespace hegadb::test::fixtures {

class FileStorageWriter {
public:
    explicit FileStorageWriter(std::string base_dir);

    void writeTable(
        std::string const& table_name,
        std::vector<std::string> const& column_names,
        std::vector<types::DataType> const& column_types,
        std::vector<crypto::OpenFHECiphertext> const& encrypted_columns,
        size_t row_count
    );

    static void writeManifest(
        catalog::TableSchema const& schema,
        std::string const& catalog_dir,
        size_t row_count
    );

    std::string getTablePath(std::string const& table_name) const;

private:
    void writeColumnSegment(
        std::string const& column_name,
        types::DataType column_type,
        crypto::OpenFHECiphertext const& ciphertext,
        size_t row_count,
        std::string const& output_path
    );

    static void ensureDirectoryExists(std::string const& path);

    std::string base_dir_;
};

} // namespace hegadb::test::fixtures

#endif // HEGADB_TEST_FIXTURES_FILE_STORAGE_WRITER_H
