using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Text;

namespace UsdBrain.Tests
{
    /// <summary>A line-for-line copy of native/script.h; change both together.</summary>
    public static class Script
    {
        public const uint LastTick = 60;
        public const uint DragFirst = 16;
        public const uint DragLast = 19;
        public const float DragValue = 7.0f;
        public const uint AiOffTick = 40;
        public const uint AiOnTick = 46;
        public const float SensorConfidence = 0.75f;
        public const string TxInput = "/BallAsset/Rig/Controls/Move.avars:tx";

        public static bool PlayerMove(ulong tick, out float x, out float y)
        {
            x = y = 0;
            if (tick >= 3 && tick <= 9)
            {
                x = 1.5f + 0.25f * tick;
                y = 0.125f * tick;
                return true;
            }
            if (tick == 10 || tick == 11)
                return true;
            if (tick >= 25 && tick <= 27)
                return false;
            if (tick >= 12)
            {
                x = 1.0f;
                y = 0.25f;
                return true;
            }
            return false;
        }

        public static bool AiMove(ulong tick, out float x, out float y)
        {
            x = y = 0;
            if ((tick >= 5 && tick <= 6) || (tick >= 25 && tick <= 27) || (tick >= 41 && tick <= 43))
            {
                x = 0.5f;
                y = -0.5f - 0.0625f * tick;
                return true;
            }
            return false;
        }

        public static bool SensorAnswer(uint n, out float value)
        {
            value = 0;
            if (n % 3u == 0u)
                return false;
            value = 0.25f * n;
            return true;
        }

        /// <summary>The script's pushes before tick <paramref name="tick"/>, in the order the C and C++ runs make them.</summary>
        public static void PushBefore(BrainInstance brain, ulong tick, uint move, uint player, uint ai, uint tx)
        {
            if (tick == AiOffTick)
                brain.SetSourceEnabled(ai, false);
            if (tick == AiOnTick)
                brain.SetSourceEnabled(ai, true);
            if (PlayerMove(tick, out float x, out float y))
                brain.PushInput(move, player, BrainValue.Float2(x, y));
            if (AiMove(tick, out x, out y))
                brain.PushInput(move, ai, BrainValue.Float2(x, y));
            if (tick >= DragFirst && tick <= DragLast)
                brain.PushDrag(tx, BrainValue.Float(DragValue));
            if (tick == DragLast + 1)
                brain.ReleaseDrag(tx);
        }
    }

    /// <summary>The record format of native/record.h.</summary>
    public static class Record
    {
        public static string Bits(float value) =>
            BitConverter.SingleToUInt32Bits(value).ToString("x8", CultureInfo.InvariantCulture);

        public static void Hex(StringBuilder text, string label, ReadOnlySpan<byte> bytes)
        {
            text.Append(label).Append(' ');
            foreach (byte b in bytes)
                text.Append(b.ToString("x2", CultureInfo.InvariantCulture));
            text.Append('\n');
        }

        public static string MoveLine(float vx, float vy, float vz, float dt) =>
            $"log move {Bits(vx)} {Bits(vy)} {Bits(vz)} {Bits(dt)}\n";

        public static string EventLine(uint output, BrainEventPhase phase, ReadOnlySpan<BrainValue> payload)
        {
            var line = new StringBuilder();
            line.Append(CultureInfo.InvariantCulture, $"log event {output} {(uint)phase} {payload.Length}");
            foreach (BrainValue v in payload)
                line.Append(CultureInfo.InvariantCulture,
                            $" {v.Type:x2}:{(uint)v.I:x8}:{Bits(v.F0)}:{Bits(v.F1)}:{Bits(v.F2)}:{Bits(v.F3)}");
            return line.Append('\n').ToString();
        }

        public static string SensorLine(uint sensor, bool answered) =>
            $"log sensor {sensor} {(answered ? 1 : 0)}\n";

        public static string ReleasedLine(uint input, BrainManipCommit commit) =>
            $"log released {input} {(uint)commit}\n";

        /// <summary>One tick of a reference file.</summary>
        public sealed class Tick
        {
            public ulong Number;
            public string Snap = string.Empty;
            public string Joints = string.Empty;
            public List<string> Log = new List<string>();
        }

        public static List<Tick> Parse(string text)
        {
            var ticks = new List<Tick>();
            Tick? current = null;
            foreach (string line in text.Split('\n'))
            {
                if (line.StartsWith("tick ", StringComparison.Ordinal))
                    current = new Tick { Number = ulong.Parse(line.AsSpan(5), CultureInfo.InvariantCulture) };
                else if (line.StartsWith("snap ", StringComparison.Ordinal))
                    current!.Snap = line.Substring(5);
                else if (line.StartsWith("joints ", StringComparison.Ordinal))
                    current!.Joints = line.Substring(7);
                else if (line.StartsWith("log ", StringComparison.Ordinal))
                    current!.Log.Add(line);
                else if (line == "end")
                    ticks.Add(current!);
            }
            return ticks;
        }

        public static string ToHex(ReadOnlySpan<byte> bytes) => Convert.ToHexString(bytes).ToLowerInvariant();

        public static string Load(string name) => File.ReadAllText(Path.Combine(Env.FixtureDir, name));
    }
}
