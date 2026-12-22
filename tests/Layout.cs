using System;
using System.Reflection;
using System.Runtime.InteropServices;

class Layout
{
    static int Main()
    {
        var t = typeof(MouseLogi.ShortcutSender).GetNestedType("INPUT", BindingFlags.NonPublic);
        int size = Marshal.SizeOf(t);
        Console.WriteLine("INPUT x{0} = {1}", IntPtr.Size * 8, size);
        return size == (IntPtr.Size == 8 ? 40 : 28) ? 0 : 1;
    }
}
