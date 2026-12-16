#nullable enable
using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.AI;

namespace UsdBrain.Unity
{
    /// <summary>
    /// The world query bridge: answers the brain's sensor queries with Unity physics and
    /// navigation, inside the tick, without allocating. What each sensor kind asks and how
    /// the answer is shaped by the sensor's result type:
    ///
    ///   Raycast    Physics.Raycast along the origin's forward, up to range.
    ///              Bool/Event: hit. Int: 1 or 0. Float: hit distance (m). Float3: hit point.
    ///   Proximity, Hearing
    ///              Physics.OverlapSphereNonAlloc of radius range.
    ///              Bool/Event: any. Int: count. Float: nearest distance (m). Float3: nearest position.
    ///   Sight      Proximity, kept to colliders within fov/2 of the origin's forward with a
    ///              clear Physics.Linecast to them; answers as Proximity.
    ///   NavQuery   NavMesh.CalculatePath to the nearest collider in range.
    ///              Bool/Event: complete path. Int: corner count. Float: the complete
    ///              path's length (m). Float3: its next corner.
    ///
    /// Distances to colliders are to Collider.ClosestPoint, which Unity computes for box,
    /// sphere, capsule and convex mesh colliders only.
    ///
    /// Positions are in the character's space, in the rig's axes and units (what the
    /// brain's other Float3 slots hold). A Float or Float3 question with nothing found gets
    /// no answer, so the slot keeps its value and ages; Bool and Int questions answer false
    /// and 0. Float2 and Quatf result types get no answer. Filter tags pick physics layers
    /// through a <see cref="BrainSensorLayerMap"/>; the character's own colliders are
    /// skipped. For rollback, a resimulated query must answer as the first run did, so keep
    /// the world as it was or record the answers.
    /// </summary>
    [AddComponentMenu("usdBrain/Brain World Query Bridge")]
    [RequireComponent(typeof(BrainCharacter))]
    public sealed class BrainWorldQueryBridge : MonoBehaviour, IBrainSensorProvider
    {
        [Serializable]
        public sealed class SensorOrigin
        {
            [Tooltip("The sensor's label (its prim name).")]
            public string sensor = string.Empty;
            public Transform? origin;
        }

        [SerializeField] BrainSensorLayerMap? layerMap = null;
        [Tooltip("Where each sensor looks from; a sensor without an entry looks from the character.")]
        [SerializeField] List<SensorOrigin> origins = new List<SensorOrigin>();
        [SerializeField] QueryTriggerInteraction triggers = QueryTriggerInteraction.Ignore;
        [SerializeField] int navMeshAreaMask = NavMesh.AllAreas;
        [Tooltip("The most colliders one overlap query considers.")]
        [SerializeField, Min(1)] int overlapCapacity = 32;

        BrainCharacter? _character;
        BrainSensorKind[] _kinds = Array.Empty<BrainSensorKind>();
        BrainValueType[] _types = Array.Empty<BrainValueType>();
        float[] _ranges = Array.Empty<float>();
        float[] _cosHalfFov = Array.Empty<float>();
        int[] _masks = Array.Empty<int>();
        Transform?[] _origins = Array.Empty<Transform?>();
        Collider[] _colliders = Array.Empty<Collider>();
        Vector3[] _corners = new Vector3[64];
        NavMeshPath? _path;
        BrainProgram? _boundTo;

        void OnEnable()
        {
            _character = GetComponent<BrainCharacter>();
            _colliders = new Collider[overlapCapacity];
            _path = new NavMeshPath();
            _character.SensorProvider = this;
        }

        void OnDisable()
        {
            if (_character != null && ReferenceEquals(_character.SensorProvider, this))
                _character.SensorProvider = null;
        }

        /// <summary>Reads every sensor's kind, range, field of view, result type, mask and origin once per program.</summary>
        void Bind(BrainProgram program)
        {
            int n = program.Sensors.Length;
            _kinds = new BrainSensorKind[n];
            _types = new BrainValueType[n];
            _ranges = new float[n];
            _cosHalfFov = new float[n];
            _masks = new int[n];
            _origins = new Transform?[n];
            for (int i = 0; i < n; ++i)
            {
                BrainSensorInfo s = program.Sensors[i];
                _kinds[i] = s.Kind;
                _types[i] = s.ResultType;
                _ranges[i] = s.Range;
                _cosHalfFov[i] = Mathf.Cos(Mathf.Clamp(s.Fov, 0f, 360f) * 0.5f * Mathf.Deg2Rad);
                _masks[i] = layerMap != null ? layerMap.MaskFor(s.FilterTags) : ~0;
                foreach (SensorOrigin o in origins)
                    if (string.Equals(o.sensor, s.Label, StringComparison.Ordinal))
                        _origins[i] = o.origin;
            }
            _boundTo = program;
        }

        public bool QuerySensor(BrainCharacterCore core, uint sensor, ref BrainValue result, ref float confidence)
        {
            if (!ReferenceEquals(_boundTo, core.Program))
                Bind(core.Program);
            if (sensor >= _kinds.Length)
                return false;
            Transform origin = _origins[sensor] != null ? _origins[sensor]! : transform;
            Vector3 from = origin.position, forward = origin.forward;
            float range = _ranges[sensor];
            int mask = _masks[sensor];
            BrainValueType type = _types[sensor];
            switch (_kinds[sensor])
            {
                case BrainSensorKind.Raycast:
                {
                    bool hit = Physics.Raycast(from, forward, out RaycastHit info, range, mask, triggers);
                    return Answer(core, type, hit, hit ? 1 : 0, info.distance, info.point, ref result);
                }
                case BrainSensorKind.Sight:
                case BrainSensorKind.Proximity:
                case BrainSensorKind.Hearing:
                {
                    bool sight = _kinds[sensor] == BrainSensorKind.Sight;
                    int count = Nearest(from, forward, range, mask, sight ? _cosHalfFov[sensor] : -2f, sight,
                                        out Vector3 nearest, out float distance);
                    return Answer(core, type, count > 0, count, distance, nearest, ref result);
                }
                case BrainSensorKind.NavQuery:
                {
                    int count = Nearest(from, forward, range, mask, -2f, false, out Vector3 target, out _);
                    if (count == 0 || _path == null || !NavMesh.CalculatePath(from, target, navMeshAreaMask, _path))
                        return Answer(core, type, false, 0, 0f, Vector3.zero, ref result, noneFound: true);
                    int corners = _path.GetCornersNonAlloc(_corners);
                    float length = 0f;
                    for (int i = 1; i < corners; ++i)
                        length += Vector3.Distance(_corners[i - 1], _corners[i]);
                    Vector3 next = corners > 1 ? _corners[1] : target;
                    bool complete = _path.status == NavMeshPathStatus.PathComplete;
                    return Answer(core, type, complete, corners, length, next, ref result);
                }
                default:
                    return false;
            }
        }

        /// <summary>Overlap of radius <paramref name="range"/>: how many colliders qualify, and the nearest one.</summary>
        int Nearest(Vector3 from, Vector3 forward, float range, int mask, float minCos, bool lineOfSight,
                    out Vector3 nearest, out float distance)
        {
            nearest = Vector3.zero;
            distance = float.PositiveInfinity;
            int found = Physics.OverlapSphereNonAlloc(from, range, _colliders, mask, triggers);
            int count = 0;
            for (int i = 0; i < found; ++i)
            {
                Collider c = _colliders[i];
                if (c.transform.IsChildOf(transform))
                    continue;
                Vector3 at = c.ClosestPoint(from);
                Vector3 to = at - from;
                float d = to.magnitude;
                if (minCos > -1f && d > 0f && Vector3.Dot(forward, to / d) < minCos)
                    continue;
                if (lineOfSight && Physics.Linecast(from, at, out RaycastHit block, mask, triggers) &&
                    block.collider != c && !block.collider.transform.IsChildOf(transform))
                    continue;
                ++count;
                if (d < distance)
                {
                    distance = d;
                    nearest = at;
                }
            }
            return count;
        }

        bool Answer(BrainCharacterCore core, BrainValueType type, bool found, int count, float distance, Vector3 point,
                    ref BrainValue result, bool noneFound = false)
        {
            switch (type)
            {
                case BrainValueType.Bool:
                case BrainValueType.Event:
                    result.I = found ? 1 : 0;
                    return true;
                case BrainValueType.Int:
                    result.I = count;
                    return true;
                case BrainValueType.Float:
                    if (!found || noneFound)
                        return false;
                    result.F0 = distance;
                    return true;
                case BrainValueType.Float3:
                    if (!found || noneFound)
                        return false;
                    BrainValue local = BrainUnityMath.PointToRig(core.Conversion, transform.InverseTransformPoint(point));
                    result.F0 = local.F0;
                    result.F1 = local.F1;
                    result.F2 = local.F2;
                    return true;
                default:
                    return false;
            }
        }
    }
}
