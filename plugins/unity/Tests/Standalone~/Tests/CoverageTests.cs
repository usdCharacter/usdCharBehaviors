using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using System.Reflection.Emit;
using System.Runtime.InteropServices;
using UsdBrain.Interop;

namespace UsdBrain.Tests
{
    /// <summary>
    /// Fails when a [DllImport] of the interop assembly is not called by the test suite: it
    /// walks the IL of every [Test] method and, transitively, of every method they call in
    /// the test and interop assemblies (lambdas and local functions through ldftn, virtual
    /// calls through every override), and lists the P/Invokes never reached. The runner
    /// runs this last; every test it walks from has run and passed by then, or the suite
    /// has already failed.
    /// </summary>
    public static class CoverageTests
    {
        [Test]
        public static void EveryBindingIsCalled()
        {
            Assembly interop = typeof(BrainC).Assembly;
            Assembly tests = typeof(CoverageTests).Assembly;
            const BindingFlags all = BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Static |
                                     BindingFlags.Instance | BindingFlags.DeclaredOnly;
            List<MethodInfo> imports = interop.GetTypes()
                .SelectMany(t => t.GetMethods(all))
                .Where(m => m.GetCustomAttribute<DllImportAttribute>() != null)
                .ToList();
            Check.True(imports.Count > 100, "the interop assembly declares the P/Invokes");

            var ours = new HashSet<Assembly> { interop, tests };
            List<MethodBase> everything = ours.SelectMany(a => a.GetTypes())
                .SelectMany(t => t.GetMethods(all).Cast<MethodBase>().Concat(t.GetConstructors(all)))
                .ToList();
            var reached = new HashSet<MethodBase>();
            var queue = new Queue<MethodBase>(tests.GetTypes()
                .SelectMany(t => t.GetMethods(BindingFlags.Public | BindingFlags.Static))
                .Where(m => m.GetCustomAttribute<TestAttribute>() != null && m.Name != nameof(EveryBindingIsCalled)));
            while (queue.Count > 0)
            {
                MethodBase method = queue.Dequeue();
                if (!reached.Add(method))
                    continue;
                foreach (MethodBase callee in Callees(method))
                {
                    MethodBase target = callee is MethodInfo mi && mi.IsGenericMethod ? mi.GetGenericMethodDefinition() : callee;
                    if (!ours.Contains(target.Module.Assembly))
                        continue;
                    queue.Enqueue(target);
                    if (target.IsVirtual || target.IsAbstract)
                        foreach (MethodBase other in everything)
                            if (other.Name == target.Name && other != target &&
                                other.GetParameters().Length == target.GetParameters().Length)
                                queue.Enqueue(other);
                    // A constructor runs its type's static constructor.
                    if (target.DeclaringType?.TypeInitializer is ConstructorInfo cctor)
                        queue.Enqueue(cctor);
                }
            }
            List<string> missed = imports.Where(m => !reached.Contains(m)).Select(m => m.Name).OrderBy(n => n).ToList();
            Check.True(missed.Count == 0, "P/Invokes the tests never call: " + string.Join(", ", missed));
        }

        static readonly Dictionary<short, OpCode> s_opcodes = typeof(OpCodes)
            .GetFields(BindingFlags.Public | BindingFlags.Static)
            .Select(f => (OpCode)f.GetValue(null)!)
            .ToDictionary(o => o.Value);

        static IEnumerable<MethodBase> Callees(MethodBase method)
        {
            byte[]? il = method.GetMethodBody()?.GetILAsByteArray();
            if (il == null)
                yield break;
            Type[]? typeArgs = method.DeclaringType?.IsGenericType == true ? method.DeclaringType.GetGenericArguments() : null;
            Type[]? methodArgs = method.IsGenericMethod ? method.GetGenericArguments() : null;
            int at = 0;
            while (at < il.Length)
            {
                short value = il[at] == 0xFE ? (short)(0xFE00 | il[at + 1]) : il[at];
                at += il[at] == 0xFE ? 2 : 1;
                OpCode op = s_opcodes[value];
                int size = op.OperandType switch
                {
                    OperandType.InlineNone => 0,
                    OperandType.ShortInlineBrTarget or OperandType.ShortInlineI or OperandType.ShortInlineVar => 1,
                    OperandType.InlineVar => 2,
                    OperandType.InlineI8 or OperandType.InlineR => 8,
                    OperandType.InlineSwitch => 4 + 4 * BitConverter.ToInt32(il, at),
                    _ => 4,
                };
                if (op.OperandType == OperandType.InlineMethod)
                {
                    int token = BitConverter.ToInt32(il, at);
                    MethodBase? callee = null;
                    try
                    {
                        callee = method.Module.ResolveMethod(token, typeArgs, methodArgs);
                    }
                    catch (ArgumentException)
                    {
                    }
                    if (callee != null)
                        yield return callee;
                }
                at += size;
            }
        }
    }
}
