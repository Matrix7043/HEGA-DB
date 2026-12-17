#ifndef HEGADB_TEST_FIXTURES_EMPLOYEE_DATA_GENERATOR_H
#define HEGADB_TEST_FIXTURES_EMPLOYEE_DATA_GENERATOR_H

#include <hegadb/catalog/TableSchema.h>
#include <hegadb/crypto/CompositeEncryption.h>
#include <hegadb/crypto/OpenFHECiphertext.h>
#include <hegadb/types/DataType.h>

#include <memory>
#include <string>
#include <vector>

namespace hegadb::test::fixtures {

struct EmployeeRecord {
    int id;
    int age;
    int salary;
    std::string dept;
};

class EmployeeDataGenerator {
public:
    explicit EmployeeDataGenerator(
        std::shared_ptr<crypto::CompositeEncryption> encryption
    );

    static catalog::TableSchema getEmployeesSchema();
    static std::vector<EmployeeRecord> generateSampleEmployees();

    crypto::OpenFHECiphertext encryptColumn(
        std::vector<std::string> const& values,
        types::DataType type
    );

private:
    crypto::Plaintext parseValue(
        std::string const& value,
        types::DataType type
    );

    std::shared_ptr<crypto::CompositeEncryption> encryption_;
};

} // namespace hegadb::test::fixtures

#endif // HEGADB_TEST_FIXTURES_EMPLOYEE_DATA_GENERATOR_H
