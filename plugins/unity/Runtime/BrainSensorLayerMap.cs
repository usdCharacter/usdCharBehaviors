#nullable enable
using System;
using System.Collections.Generic;
using UnityEngine;

namespace UsdBrain.Unity
{
    /// <summary>
    /// How a sensor's filter tags (Sensor brain:filterTags, authored in USD) become Unity
    /// physics layers: each tag names a LayerMask, and a sensor queries the union of its
    /// tags' masks. A tag with no entry is ignored; a sensor with no mapped tag queries
    /// <see cref="UnmappedMask"/>.
    /// </summary>
    [CreateAssetMenu(menuName = "usdBrain/Sensor Layer Map", fileName = "BrainSensorLayerMap")]
    public sealed class BrainSensorLayerMap : ScriptableObject
    {
        [Serializable]
        public sealed class Entry
        {
            public string tag = string.Empty;
            public LayerMask layers;
        }

        [SerializeField] List<Entry> entries = new List<Entry>();
        [Tooltip("The mask of a sensor none of whose tags is mapped, and of a sensor without tags.")]
        [SerializeField] LayerMask unmappedMask = ~0;

        public IReadOnlyList<Entry> Entries => entries;
        public LayerMask UnmappedMask => unmappedMask;

        /// <summary>The union of the masks of <paramref name="tags"/>; <see cref="UnmappedMask"/> when none is mapped.</summary>
        public int MaskFor(string[] tags)
        {
            int mask = 0;
            bool mapped = false;
            foreach (string tag in tags)
            {
                foreach (Entry e in entries)
                {
                    if (string.Equals(e.tag, tag, StringComparison.Ordinal))
                    {
                        mask |= e.layers.value;
                        mapped = true;
                    }
                }
            }
            return mapped ? mask : unmappedMask.value;
        }
    }
}
