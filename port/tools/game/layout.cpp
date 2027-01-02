// Keeps the layout the game's data has on x86 when the same LLVM IR is compiled for ARM.
//
// Microsoft's x86 ABI aligns a vector of 16 bytes to 16, ARM's to 8, so structures that hold one differ in size and
// offsets. Every address computed from such a type becomes a plain sum of bytes with the x86 offsets, and local
// variables get their x86 size. A global variable whose size differs stops the build.
// Reads IR from the standard input and writes the changed IR to the standard output.
#include <llvm/ADT/MapVector.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/IRReader/IRReader.h>
#include <llvm/Support/SourceMgr.h>
#include <llvm/Support/raw_ostream.h>
using namespace llvm;

int main()
{
	LLVMContext context;
	SMDiagnostic error;
	auto module = parseIRFile("-", error, context);
	if (!module) { error.print("layout", errs()); return 1; }
	DataLayout x86("e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-n8:16:32-a:0:32-S32");
	DataLayout arm("e-m:e-p:32:32-Fi8-i64:64-v128:64:128-a:0:32-n32-S64");
	auto byte = Type::getInt8Ty(context);
	int bad = 0;
	for (auto &g : module->globals()) {
		Type *t = g.getValueType();
		if (!t->isSized() || g.isDeclaration() || x86.getTypeAllocSize(t) == arm.getTypeAllocSize(t)) continue;
		errs() << "layout: the global " << g.getName() << " has another size on ARM\n"; bad++;
	}
	for (auto &f : *module) for (auto &block : f) for (auto it = block.begin(); it != block.end();) {
		Instruction *ins = &*it++;
		if (auto a = dyn_cast<AllocaInst>(ins)) {
			auto size = x86.getTypeAllocSize(a->getAllocatedType());
			if (size != arm.getTypeAllocSize(a->getAllocatedType())) a->setAllocatedType(ArrayType::get(byte, size.getFixedValue()));
		}
		auto gep = dyn_cast<GetElementPtrInst>(ins);
		if (!gep || gep->getSourceElementType() == byte) continue;
		SmallMapVector<Value *, APInt, 4> x, y;
		APInt fixedX(32, 0), fixedY(32, 0);
		if (!gep->collectOffset(x86, 32, x, fixedX) || !gep->collectOffset(arm, 32, y, fixedY)) return 2;
		if (fixedX == fixedY && std::equal(x.begin(), x.end(), y.begin(), y.end())) continue;
		IRBuilder<> b(gep);
		Value *offset = b.getInt(fixedX);
		for (auto &term : x) offset = b.CreateAdd(offset, b.CreateMul(b.CreateSExtOrTrunc(term.first, b.getInt32Ty()), b.getInt(term.second)));
		gep->replaceAllUsesWith(b.CreateGEP(byte, gep->getPointerOperand(), offset));
		gep->eraseFromParent();
	}
	if (verifyModule(*module, &errs()) || bad) return 3;
	module->print(outs(), nullptr);
}
