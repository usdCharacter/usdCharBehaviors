using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using UsdBrain.Interop;

namespace UsdBrain.Tests
{
    /// <summary>Marks a test: a public static parameterless method.</summary>
    [AttributeUsage(AttributeTargets.Method)]
    public sealed class TestAttribute : Attribute { }

    public sealed class AssertionException : Exception
    {
        public AssertionException(string message) : base(message) { }
    }

    public static class Check
    {
        public static void True(bool condition, string what)
        {
            if (!condition)
                throw new AssertionException(what);
        }

        public static void Equal<T>(T expected, T actual, string what)
        {
            if (!EqualityComparer<T>.Default.Equals(expected, actual))
                throw new AssertionException($"{what}: expected {expected}, got {actual}");
        }

        public static void Near(double expected, double actual, double tolerance, string what)
        {
            if (!(Math.Abs(expected - actual) <= tolerance))
                throw new AssertionException($"{what}: expected {expected:R}, got {actual:R} (tolerance {tolerance})");
        }

        public static T Throws<T>(Action action, string what) where T : Exception
        {
            try
            {
                action();
            }
            catch (T e)
            {
                return e;
            }
            catch (Exception e)
            {
                throw new AssertionException($"{what}: expected {typeof(T).Name}, got {e.GetType().Name}: {e.Message}");
            }
            throw new AssertionException($"{what}: expected {typeof(T).Name}, nothing was thrown");
        }
    }

    /// <summary>Where the native library and the fixtures are, and which exports the library lacks.</summary>
    public static class Env
    {
        static IntPtr s_library;

        public static string NativeDir { get; private set; } = string.Empty;
        public static string FixtureDir { get; private set; } = string.Empty;

        public static void Init(string nativeDir, string fixtureDir)
        {
            NativeDir = Path.GetFullPath(nativeDir);
            FixtureDir = Path.GetFullPath(fixtureDir);
            string file = OperatingSystem.IsWindows() ? "usdbrain_unity.dll"
                        : OperatingSystem.IsMacOS() ? "libusdbrain_unity.dylib"
                        : "libusdbrain_unity.so";
            s_library = NativeLibrary.Load(Path.Combine(NativeDir, file));
            NativeLibrary.SetDllImportResolver(typeof(BrainC).Assembly, (name, assembly, path) =>
                name == BrainLibrary.Name ? s_library : IntPtr.Zero);
        }

        /// <summary>True when the loaded library exports <paramref name="symbol"/>.</summary>
        public static bool Exports(string symbol) => NativeLibrary.TryGetExport(s_library, symbol, out _);

        public static byte[] Fixture(string name) => File.ReadAllBytes(Path.Combine(FixtureDir, name));

        public static readonly List<string> Notes = new List<string>();
    }

    public static class Runner
    {
        public static int Main(string[] args)
        {
            string nativeDir = Environment.GetEnvironmentVariable("USDBRAIN_UNITY_NATIVE_DIR") ?? string.Empty;
            string fixtureDir = Environment.GetEnvironmentVariable("USDBRAIN_UNITY_FIXTURE_DIR") ?? string.Empty;
            string? filter = null;
            for (int i = 0; i + 1 < args.Length; i += 2)
            {
                switch (args[i])
                {
                    case "--native": nativeDir = args[i + 1]; break;
                    case "--fixtures": fixtureDir = args[i + 1]; break;
                    case "--filter": filter = args[i + 1]; break;
                }
            }
            if (nativeDir.Length == 0 || fixtureDir.Length == 0)
            {
                Console.WriteLine("usage: UsdBrain.Standalone.Tests --native <dir> --fixtures <dir> [--filter <text>]");
                return 2;
            }
            Env.Init(nativeDir, fixtureDir);

            var tests = typeof(Runner).Assembly.GetTypes()
                .SelectMany(t => t.GetMethods(BindingFlags.Public | BindingFlags.Static))
                .Where(m => m.GetCustomAttribute<TestAttribute>() != null)
                .OrderBy(m => m.DeclaringType!.Name).ThenBy(m => m.Name)
                .ToList();
            // The coverage check reads what the others called, so it runs last.
            tests.Sort((a, b) => (a.Name == nameof(CoverageTests.EveryBindingIsCalled) ? 1 : 0)
                                 .CompareTo(b.Name == nameof(CoverageTests.EveryBindingIsCalled) ? 1 : 0));
            int failed = 0, ran = 0;
            foreach (MethodInfo test in tests)
            {
                string name = test.DeclaringType!.Name + "." + test.Name;
                if (filter != null && !name.Contains(filter, StringComparison.Ordinal))
                    continue;
                ++ran;
                try
                {
                    test.Invoke(null, null);
                    Console.WriteLine("PASS " + name);
                }
                catch (TargetInvocationException e)
                {
                    ++failed;
                    Console.WriteLine("FAIL " + name + ": " + (e.InnerException?.ToString() ?? e.ToString()));
                }
            }
            foreach (string note in Env.Notes.Distinct())
                Console.WriteLine("NOTE " + note);
            Console.WriteLine($"{ran - failed} of {ran} tests passed");
            return failed == 0 && ran > 0 ? 0 : 1;
        }
    }
}
