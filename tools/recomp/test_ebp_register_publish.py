"""A frameless function that loads ebp as a plain register hands it to its callees.

EA's TGQ decoder in Quidditch World Cup keeps its bit-stream base in ebp (sub_0016E68F: mov ebp, [esi+0x200]) and
calls helpers that read [ebp + edx*4] without setting ebp. Only frames were re-published before calls, so the
helpers read a stale g_seh_ebp.
"""
import unittest


class _Insn:
    def __init__(self, mnemonic, op_str=""):
        self.mnemonic = mnemonic
        self.op_str = op_str


class _T:
    from tools.recomp.translator import FunctionTranslator
    _EBP_READ_ONLY = FunctionTranslator._EBP_READ_ONLY
    _func_writes_ebp = FunctionTranslator._func_writes_ebp


class EbpRegisterPublishTest(unittest.TestCase):
    def test_load_into_ebp(self):
        self.assertTrue(_T()._func_writes_ebp([_Insn("push", "ebp"), _Insn("mov", "ebp, dword ptr [esi + 0x200]"),
                                               _Insn("call", "0x16deb0")]))

    def test_arithmetic_on_ebp(self):
        self.assertTrue(_T()._func_writes_ebp([_Insn("add", "ebp, eax")]))

    def test_reads_only(self):
        insns = [_Insn("push", "ebp"), _Insn("cmp", "ebp, 4"), _Insn("mov", "eax, dword ptr [ebp + edx*4]"),
                 _Insn("test", "ebp, ebp")]
        self.assertFalse(_T()._func_writes_ebp(insns))

    def test_xchg(self):
        self.assertTrue(_T()._func_writes_ebp([_Insn("xchg", "eax, ebp")]))


if __name__ == "__main__":
    unittest.main()
