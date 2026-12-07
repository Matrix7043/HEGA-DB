#include <hegadb/server/evaluator/ComparisonEvaluator.h>
#include <hegadb/server/evaluator/ComparisonPolynomial.h>
#include <hegadb/logging/Logger.h>
#include <algorithm>
#include <cmath>
#include <list>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace hegadb::server::evaluator {

ComparisonEvaluator::ComparisonEvaluator(crypto::OpenFHEContext& crypto_context)
    : crypto_context_(crypto_context)
{
}

execution::EncryptedMask ComparisonEvaluator::evaluate(
    crypto::OpenFHECiphertext const& left,
    operations::ComparisonOp op,
    crypto::OpenFHECiphertext const& right)
{
    auto ctx = (left.getSchemeType() == crypto::SchemeType::BFV)
        ? crypto_context_.getBFVContext()
        : crypto_context_.getCKKSContext();

    logging::debug("ComparisonEvaluator: Evaluating CT vs CT comparison");

    auto diff = ctx->EvalSub(left.getCiphertext(), right.getCiphertext());
    auto neg_diff = ctx->EvalSub(right.getCiphertext(), left.getCiphertext());

    return evaluateOpOnDiff(
        diff,
        neg_diff,
        op,
        ctx,
        left.getSchemeType(),
        left.getOriginalType());
}

execution::EncryptedMask ComparisonEvaluator::evaluate(
    crypto::OpenFHECiphertext const& left,
    operations::ComparisonOp op,
    lbcrypto::Plaintext right_pt)
{
    auto ctx = (left.getSchemeType() == crypto::SchemeType::BFV)
        ? crypto_context_.getBFVContext()
        : crypto_context_.getCKKSContext();

    logging::debug("ComparisonEvaluator: Evaluating CT vs PT comparison (zero depth sub)");

    auto pt = right_pt;
    auto diff = ctx->EvalSub(left.getCiphertext(), pt);

    // Compute neg_diff = right_pt - left = -(left - right_pt)
    auto neg_diff = ctx->EvalNegate(diff);

    return evaluateOpOnDiff(
        diff,
        neg_diff,
        op,
        ctx,
        left.getSchemeType(),
        left.getOriginalType());
}

execution::EncryptedMask ComparisonEvaluator::evaluate(
    crypto::OpenFHECiphertext const& left,
    operations::ComparisonOp op,
    int64_t literal_val)
{
    auto ctx = (left.getSchemeType() == crypto::SchemeType::BFV)
        ? crypto_context_.getBFVContext()
        : crypto_context_.getCKKSContext();

    std::vector<int64_t> broadcast_vec(ctx->GetRingDimension(), literal_val);
    auto pt = ctx->MakePackedPlaintext(broadcast_vec);

    return evaluate(left, op, pt);
}

execution::EncryptedMask ComparisonEvaluator::evaluateOpOnDiff(
    lbcrypto::Ciphertext<lbcrypto::DCRTPoly> const& diff,
    lbcrypto::Ciphertext<lbcrypto::DCRTPoly> const& neg_diff,
    operations::ComparisonOp op,
    lbcrypto::CryptoContext<lbcrypto::DCRTPoly> ctx,
    crypto::SchemeType scheme_type,
    types::DataType original_type)
{
    lbcrypto::Ciphertext<lbcrypto::DCRTPoly> result_ct;

    switch (op) {
    case operations::ComparisonOp::EQ:
        result_ct = evaluateEQOnDiff(diff, ctx);
        break;
    case operations::ComparisonOp::NEQ:
        result_ct = evaluateNEQOnDiff(diff, ctx);
        break;
    case operations::ComparisonOp::LT:
        result_ct = evaluateLTOnDiff(diff, ctx);
        break;
    case operations::ComparisonOp::GT:
        result_ct = evaluateGTOnDiff(neg_diff, ctx);
        break;
    case operations::ComparisonOp::LTE:
        result_ct = evaluateLTEOnDiff(diff, neg_diff, ctx);
        break;
    case operations::ComparisonOp::GTE:
        result_ct = evaluateGTEOnDiff(diff, neg_diff, ctx);
        break;
    default:
        logging::error("ComparisonEvaluator: Unknown comparison operator");
        throw std::runtime_error("Unknown comparison operator");
    }

    return execution::EncryptedMask(
        crypto::OpenFHECiphertext(result_ct, scheme_type, original_type),
        execution::MaskKind::DIFF_NONZERO);
}

namespace {

struct ContextScalarCache {
    std::weak_ptr<lbcrypto::CryptoContextImpl<lbcrypto::DCRTPoly>> ctx_weak;
    std::vector<int64_t> scratch;
    std::unordered_map<int64_t, lbcrypto::Plaintext> plaintexts;
};

} // namespace

lbcrypto::Plaintext ComparisonEvaluator::getScalarPlaintext(
    lbcrypto::CryptoContext<lbcrypto::DCRTPoly> const& ctx,
    int64_t value)
{
    static std::mutex cache_mutex;
    static std::list<ContextScalarCache> caches;

    std::lock_guard<std::mutex> lock(cache_mutex);

    // Prune expired contexts so temporary test contexts never leak cached plaintexts
    caches.remove_if([](ContextScalarCache const& entry) {
        return entry.ctx_weak.expired();
    });

    ContextScalarCache* target = nullptr;
    for (auto& entry : caches) {
        if (entry.ctx_weak.lock() == ctx) {
            target = &entry;
            break;
        }
    }

    if (!target) {
        if (caches.size() >= 4) {
            caches.pop_front();
        }
        caches.push_back(ContextScalarCache {
            ctx,
            std::vector<int64_t>(ctx->GetRingDimension(), 0),
            {}
        });
        target = &caches.back();
    }

    auto it = target->plaintexts.find(value);
    if (it != target->plaintexts.end()) {
        return it->second;
    }

    std::fill(target->scratch.begin(), target->scratch.end(), value);
    auto pt = ctx->MakePackedPlaintext(target->scratch);
    pt->SetFormat(Format::EVALUATION);
    target->plaintexts.emplace(value, pt);
    return pt;
}

lbcrypto::Plaintext ComparisonEvaluator::getOnesPlaintext(
    lbcrypto::CryptoContext<lbcrypto::DCRTPoly> const& ctx)
{
    return getScalarPlaintext(ctx, 1);
}

lbcrypto::Ciphertext<lbcrypto::DCRTPoly> ComparisonEvaluator::evalExponentiationBySquaring(
    lbcrypto::Ciphertext<lbcrypto::DCRTPoly> const& base,
    uint64_t exponent,
    lbcrypto::CryptoContext<lbcrypto::DCRTPoly> ctx)
{
    if (exponent == 0) {
        // Return ciphertext encrypting 1 in all slots: Enc(0) + 1
        auto zero_ct = ctx->EvalSub(base, base);
        auto pt_one = getOnesPlaintext(ctx);
        return ctx->EvalAdd(zero_ct, pt_one);
    }

    lbcrypto::Ciphertext<lbcrypto::DCRTPoly> result = nullptr;
    auto power = base;
    uint64_t exp = exponent;

    while (exp > 0) {
        if (exp & 1) {
            if (!result) {
                result = power;
            } else {
                result = ctx->EvalMult(result, power);
                ctx->RelinearizeInPlace(result);
            }
        }
        exp >>= 1;
        if (exp > 0) {
            power = ctx->EvalSquare(power);
        }
    }

    return result;
}

lbcrypto::Ciphertext<lbcrypto::DCRTPoly> ComparisonEvaluator::evaluateEQOnDiff(
    lbcrypto::Ciphertext<lbcrypto::DCRTPoly> const& diff,
    lbcrypto::CryptoContext<lbcrypto::DCRTPoly> ctx)
{
    uint64_t p = ctx->GetCryptoParameters()->GetPlaintextModulus();

    // EQ(x, y) = 1 - (x - y)^(p - 1) mod p
    auto pow_ct = evalExponentiationBySquaring(diff, p - 1, ctx);
    auto neg_pow = ctx->EvalNegate(pow_ct);
    auto pt_one = getOnesPlaintext(ctx);

    return ctx->EvalAdd(neg_pow, pt_one);
}

lbcrypto::Ciphertext<lbcrypto::DCRTPoly> ComparisonEvaluator::evaluateNEQOnDiff(
    lbcrypto::Ciphertext<lbcrypto::DCRTPoly> const& diff,
    lbcrypto::CryptoContext<lbcrypto::DCRTPoly> ctx)
{
    uint64_t p = ctx->GetCryptoParameters()->GetPlaintextModulus();

    // NEQ(x, y) = (x - y)^(p - 1) mod p
    return evalExponentiationBySquaring(diff, p - 1, ctx);
}

lbcrypto::Ciphertext<lbcrypto::DCRTPoly> ComparisonEvaluator::evaluateLTOnDiff(
    lbcrypto::Ciphertext<lbcrypto::DCRTPoly> const& diff,
    lbcrypto::CryptoContext<lbcrypto::DCRTPoly> ctx)
{
    // Evaluates indicator polynomial P(diff) using Paterson-Stockmeyer.
    // For 8-bit signed differences in [-255, 255] (with p = 65537):
    //   P(diff) = 1 if diff < 0
    //   P(diff) = 0 if diff >= 0
    auto const& coeffs = getLessThanPolynomialCoeffs();
    return evalPatersonStockmeyer(diff, coeffs, ctx);
}

lbcrypto::Ciphertext<lbcrypto::DCRTPoly> ComparisonEvaluator::evaluateGTOnDiff(
    lbcrypto::Ciphertext<lbcrypto::DCRTPoly> const& neg_diff,
    lbcrypto::CryptoContext<lbcrypto::DCRTPoly> ctx)
{
    // GT(x, y) = LT(y, x) evaluated on neg_diff = (y - x)
    return evaluateLTOnDiff(neg_diff, ctx);
}

lbcrypto::Ciphertext<lbcrypto::DCRTPoly> ComparisonEvaluator::evaluateLTEOnDiff(
    lbcrypto::Ciphertext<lbcrypto::DCRTPoly> const& diff,
    lbcrypto::Ciphertext<lbcrypto::DCRTPoly> const& /*neg_diff*/,
    lbcrypto::CryptoContext<lbcrypto::DCRTPoly> ctx)
{
    // LE(x, y) = LT(x, y) + EQ(x, y) mod p
    auto lt_ct = evaluateLTOnDiff(diff, ctx);
    auto eq_ct = evaluateEQOnDiff(diff, ctx);

    return ctx->EvalAdd(lt_ct, eq_ct);
}

lbcrypto::Ciphertext<lbcrypto::DCRTPoly> ComparisonEvaluator::evaluateGTEOnDiff(
    lbcrypto::Ciphertext<lbcrypto::DCRTPoly> const& diff,
    lbcrypto::Ciphertext<lbcrypto::DCRTPoly> const& neg_diff,
    lbcrypto::CryptoContext<lbcrypto::DCRTPoly> ctx)
{
    // GE(x, y) = GT(x, y) + EQ(x, y) mod p
    auto gt_ct = evaluateGTOnDiff(neg_diff, ctx);
    auto eq_ct = evaluateEQOnDiff(diff, ctx);

    return ctx->EvalAdd(gt_ct, eq_ct);
}

lbcrypto::Ciphertext<lbcrypto::DCRTPoly> ComparisonEvaluator::evalPatersonStockmeyer(
    lbcrypto::Ciphertext<lbcrypto::DCRTPoly> const& x,
    std::vector<int64_t> const& coeffs,
    lbcrypto::CryptoContext<lbcrypto::DCRTPoly> ctx)
{
    if (coeffs.empty()) {
        return ctx->EvalSub(x, x);
    }

    size_t d = coeffs.size() - 1; // degree
    if (d == 0) {
        auto pt_c = getScalarPlaintext(ctx, coeffs[0]);
        return ctx->EvalAdd(ctx->EvalSub(x, x), pt_c);
    }

    // Optimal baby-step size ~sqrt(d) minimizes total ct*ct multiplications
    // (e.g., for d = 510: k = 23, m = 23 -> 65 ct*ct mults at depth 11).
    size_t k = static_cast<size_t>(std::round(std::sqrt(static_cast<double>(d))));
    k = std::max<size_t>(1, std::min(k, d));
    size_t m = (d + k) / k;

    // 1. Powers x^1, ..., x^k computed in a balanced binary tree (using EvalSquare on even indices)
    std::vector<lbcrypto::Ciphertext<lbcrypto::DCRTPoly>> baby_steps(k + 1);
    baby_steps[1] = x;
    if (k >= 2) {
        baby_steps[2] = ctx->EvalSquare(x);
    }
    for (size_t i = 3; i <= k; ++i) {
        size_t half = i / 2;
        if (i % 2 == 0) {
            baby_steps[i] = ctx->EvalSquare(baby_steps[half]);
        } else {
            baby_steps[i] = ctx->EvalMult(baby_steps[half], baby_steps[i - half]);
            ctx->RelinearizeInPlace(baby_steps[i]);
        }
    }

    // 2. Giant steps w_j = x^(j*k) computed in a balanced binary tree
    std::vector<lbcrypto::Ciphertext<lbcrypto::DCRTPoly>> giant_steps(m);
    if (m > 1) {
        giant_steps[1] = baby_steps[k];
        for (size_t j = 2; j < m; ++j) {
            size_t half = j / 2;
            if (j % 2 == 0) {
                giant_steps[j] = ctx->EvalSquare(giant_steps[half]);
            } else {
                giant_steps[j] = ctx->EvalMult(giant_steps[half], giant_steps[j - half]);
                ctx->RelinearizeInPlace(giant_steps[j]);
            }
        }
    }

    // 3. Compute B_j(x) and total polynomial sum
    lbcrypto::Ciphertext<lbcrypto::DCRTPoly> total_res = nullptr;

    for (size_t j = 0; j < m; ++j) {
        lbcrypto::Ciphertext<lbcrypto::DCRTPoly> block_sum = nullptr;
        int64_t const c0 = coeffs[j * k];

        for (size_t i = 1; i < k && (j * k + i) <= d; ++i) {
            int64_t coeff = coeffs[j * k + i];
            if (coeff == 0) continue;

            auto pt_c = getScalarPlaintext(ctx, coeff);
            auto term = ctx->EvalMult(baby_steps[i], pt_c);
            block_sum = (!block_sum) ? term : ctx->EvalAdd(block_sum, term);
        }

        if (c0 != 0) {
            auto pt_c0 = getScalarPlaintext(ctx, c0);
            block_sum = (!block_sum)
                ? ctx->EvalAdd(ctx->EvalSub(x, x), pt_c0)
                : ctx->EvalAdd(block_sum, pt_c0);
        }

        if (block_sum) {
            lbcrypto::Ciphertext<lbcrypto::DCRTPoly> block_term;
            if (j == 0) {
                block_term = block_sum;
            } else {
                block_term = ctx->EvalMult(block_sum, giant_steps[j]);
                ctx->RelinearizeInPlace(block_term);
            }

            total_res = (!total_res) ? block_term : ctx->EvalAdd(total_res, block_term);
        }
    }

    return total_res ? total_res : ctx->EvalSub(x, x);
}

} // namespace hegadb::server::evaluator

