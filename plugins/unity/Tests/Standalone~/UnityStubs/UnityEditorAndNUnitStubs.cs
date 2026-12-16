// TEST-ONLY STUBS (see UnityStubs.csproj): declarations only, every body throws.
using System;

namespace UnityEditor
{
    public class Editor : UnityEngine.ScriptableObject
    {
        public UnityEngine.Object target => throw UnityEngine.Stub.Fail();
        public virtual void OnInspectorGUI() => throw UnityEngine.Stub.Fail();
        public virtual bool RequiresConstantRepaint() => throw UnityEngine.Stub.Fail();
        public bool DrawDefaultInspector() => throw UnityEngine.Stub.Fail();
    }

    [AttributeUsage(AttributeTargets.Class)]
    public sealed class CustomEditor : Attribute
    {
        public CustomEditor(Type inspectedType) { }
    }

    public sealed class DefaultAsset : UnityEngine.Object { }

    public enum MessageType { None = 0, Info = 1, Warning = 2, Error = 3 }

    public static class EditorGUILayout
    {
        public static void Space() => throw UnityEngine.Stub.Fail();
        public static void LabelField(string label, string label2) => throw UnityEngine.Stub.Fail();
        public static void LabelField(string label, UnityEngine.GUIStyle style) => throw UnityEngine.Stub.Fail();
        public static void HelpBox(string message, MessageType type) => throw UnityEngine.Stub.Fail();
        public static bool Foldout(bool foldout, string content, bool toggleOnLabelClick) => throw UnityEngine.Stub.Fail();
    }

    public static class EditorGUI
    {
        public static int indentLevel { get => throw UnityEngine.Stub.Fail(); set => throw UnityEngine.Stub.Fail(); }
    }

    public static class EditorStyles
    {
        public static UnityEngine.GUIStyle boldLabel => throw UnityEngine.Stub.Fail();
    }

    public static class AssetDatabase
    {
        public static string GetAssetPath(UnityEngine.Object assetObject) => throw UnityEngine.Stub.Fail();
        public static T LoadAssetAtPath<T>(string assetPath) where T : UnityEngine.Object => throw UnityEngine.Stub.Fail();
        public static bool IsValidFolder(string path) => throw UnityEngine.Stub.Fail();
        public static bool DeleteAsset(string path) => throw UnityEngine.Stub.Fail();
        public static void Refresh() => throw UnityEngine.Stub.Fail();
    }

    public sealed class SerializedObject
    {
        public SerializedObject(UnityEngine.Object obj) => throw UnityEngine.Stub.Fail();
        public SerializedProperty FindProperty(string propertyPath) => throw UnityEngine.Stub.Fail();
        public bool ApplyModifiedPropertiesWithoutUndo() => throw UnityEngine.Stub.Fail();
    }

    public sealed class SerializedProperty
    {
        public int arraySize { get => throw UnityEngine.Stub.Fail(); set => throw UnityEngine.Stub.Fail(); }
        public string stringValue { get => throw UnityEngine.Stub.Fail(); set => throw UnityEngine.Stub.Fail(); }
        public int intValue { get => throw UnityEngine.Stub.Fail(); set => throw UnityEngine.Stub.Fail(); }
        public SerializedProperty GetArrayElementAtIndex(int index) => throw UnityEngine.Stub.Fail();
        public SerializedProperty FindPropertyRelative(string relativePropertyPath) => throw UnityEngine.Stub.Fail();
    }
}

namespace UnityEngine
{
    public sealed class GUIStyle { }
}

namespace UnityEditor.AssetImporters
{
    public abstract class ScriptedImporter : UnityEngine.Object
    {
        public abstract void OnImportAsset(AssetImportContext ctx);
    }

    [AttributeUsage(AttributeTargets.Class)]
    public sealed class ScriptedImporterAttribute : Attribute
    {
        public ScriptedImporterAttribute(int version, string ext) { }
    }

    public sealed class AssetImportContext
    {
        public string assetPath => throw UnityEngine.Stub.Fail();
        public void AddObjectToAsset(string identifier, UnityEngine.Object obj) => throw UnityEngine.Stub.Fail();
        public void SetMainObject(UnityEngine.Object obj) => throw UnityEngine.Stub.Fail();
        public void LogImportError(string msg, UnityEngine.Object obj = null) => throw UnityEngine.Stub.Fail();
        public void DependsOnSourceAsset(string path) => throw UnityEngine.Stub.Fail();
    }
}

namespace NUnit.Framework
{
    [AttributeUsage(AttributeTargets.Method)]
    public sealed class TestAttribute : Attribute { }

    [AttributeUsage(AttributeTargets.Method)]
    public sealed class TearDownAttribute : Attribute { }

    public static class Assert
    {
        public static void That(object actual, IResolveConstraint expression) => throw UnityEngine.Stub.Fail();
        public static void That(object actual, IResolveConstraint expression, string message) => throw UnityEngine.Stub.Fail();
        public static void Ignore(string message) => throw UnityEngine.Stub.Fail();
    }

    public interface IResolveConstraint { }

    public class Constraint : IResolveConstraint
    {
        public Constraint Within(object amount) => throw UnityEngine.Stub.Fail();
    }

    public static class Is
    {
        public static Constraint True => throw UnityEngine.Stub.Fail();
        public static Constraint Null => throw UnityEngine.Stub.Fail();
        public static IsNot Not => throw UnityEngine.Stub.Fail();
        public static Constraint EqualTo(object expected) => throw UnityEngine.Stub.Fail();
        public static Constraint GreaterThan(object expected) => throw UnityEngine.Stub.Fail();
        public static Constraint GreaterThanOrEqualTo(object expected) => throw UnityEngine.Stub.Fail();
        public static Constraint LessThan(object expected) => throw UnityEngine.Stub.Fail();
    }

    public sealed class IsNot
    {
        public Constraint Null => throw UnityEngine.Stub.Fail();
    }
}
