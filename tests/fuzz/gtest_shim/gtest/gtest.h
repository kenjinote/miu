#pragma once
#include <vector>

// Minimal zero-dependency GoogleTest shim allowing upstream
// include/compact_enc_det/compact_enc_det_fuzz_test.cc to compile and run
// directly under CTest + ASan/UBSan without external network dependencies.
namespace testing {

class Test {
public:
    virtual ~Test() = default;
    virtual void SetUp() {}
    virtual void TearDown() {}
};

using TestBodyFn = void (*)();

inline std::vector<TestBodyFn>& registeredTests() {
    static std::vector<TestBodyFn> tests;
    return tests;
}

struct TestRegistrar {
    explicit TestRegistrar(TestBodyFn fn) { registeredTests().push_back(fn); }
};

inline int RunAllRegisteredTests() {
    for (TestBodyFn fn : registeredTests()) {
        fn();
    }
    return 0;
}

} // namespace testing

#define TEST_F(TestFixture, TestName)                                      \
    class TestFixture##_##TestName##_Impl : public TestFixture {           \
    public:                                                                \
        void RunBody();                                                    \
        static void Invoke() {                                             \
            TestFixture##_##TestName##_Impl inst;                          \
            inst.SetUp();                                                  \
            inst.RunBody();                                                \
            inst.TearDown();                                               \
        }                                                                  \
    };                                                                     \
    static ::testing::TestRegistrar                                        \
        g_reg_##TestFixture##_##TestName(&TestFixture##_##TestName##_Impl::Invoke); \
    void TestFixture##_##TestName##_Impl::RunBody()
