// <copyright file="VeyloraX25519.cs" company="MUnique">
// Licensed under the MIT License. See LICENSE file in the project root for full license information.
// </copyright>

namespace MUnique.Client.Library;

using System;
using System.Security.Cryptography;

/// <summary>
/// Self-contained constant-time X25519 (Curve25519 Diffie-Hellman, RFC 7748) implementation
/// with zero external dependencies (adapted from public-domain TweetNaCl).
/// </summary>
internal static class VeyloraX25519
{
    /// <summary>Length of an X25519 private key, public key, or shared secret in bytes.</summary>
    public const int KeyLength = 32;

    private static readonly byte[] BasePoint =
    [
        9, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    ];

    private static readonly long[] Constant121665 =
    [
        0xDB41, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    ];

    /// <summary>Generates a new ephemeral X25519 private key.</summary>
    /// <returns>A 32-byte clamped private key.</returns>
    public static byte[] GeneratePrivateKey()
    {
        var key = RandomNumberGenerator.GetBytes(KeyLength);
        key[0] &= 248;
        key[31] &= 127;
        key[31] |= 64;
        return key;
    }

    /// <summary>Derives the X25519 public key corresponding to <paramref name="privateKey"/>.</summary>
    /// <param name="privateKey">The 32-byte private key.</param>
    /// <returns>The 32-byte public key.</returns>
    public static byte[] GetPublicKey(ReadOnlySpan<byte> privateKey)
    {
        var pub = new byte[KeyLength];
        ScalarMult(pub, privateKey, BasePoint);
        return pub;
    }

    /// <summary>Computes the X25519 shared secret and rejects all-zero outputs per RFC 7748.</summary>
    /// <param name="privateKey">Our 32-byte private key.</param>
    /// <param name="peerPublicKey">The peer's 32-byte public key.</param>
    /// <param name="sharedSecret">Buffer receiving the 32-byte shared secret.</param>
    /// <returns><c>true</c> if valid; otherwise, <c>false</c>.</returns>
    public static bool TryComputeSharedSecret(ReadOnlySpan<byte> privateKey, ReadOnlySpan<byte> peerPublicKey, Span<byte> sharedSecret)
    {
        if (privateKey.Length != KeyLength || peerPublicKey.Length != KeyLength || sharedSecret.Length < KeyLength)
        {
            return false;
        }

        ScalarMult(sharedSecret[..KeyLength], privateKey, peerPublicKey);
        byte nonZero = 0;
        for (int i = 0; i < KeyLength; i++)
        {
            nonZero |= sharedSecret[i];
        }

        return nonZero != 0;
    }

    /// <summary>Computes RFC 7748 X25519 scalar multiplication <c>q = n * p</c>.</summary>
    /// <param name="output">Output 32-byte buffer.</param>
    /// <param name="scalar">32-byte scalar.</param>
    /// <param name="point">32-byte u-coordinate.</param>
    public static void ScalarMult(Span<byte> output, ReadOnlySpan<byte> scalar, ReadOnlySpan<byte> point)
    {
        Span<byte> z = stackalloc byte[32];
        scalar[..KeyLength].CopyTo(z);
        z[31] = (byte)((z[31] & 127) | 64);
        z[0] &= 248;

        long[] x = new long[16];
        long[] a = new long[16];
        long[] b = new long[16];
        long[] c = new long[16];
        long[] d = new long[16];
        long[] e = new long[16];
        long[] f = new long[16];

        Unpack25519(x, point);
        x.CopyTo(b, 0);
        a[0] = 1;
        d[0] = 1;

        for (int i = 254; i >= 0; --i)
        {
            long r = (z[i >> 3] >> (i & 7)) & 1;
            Sel25519(a, b, r);
            Sel25519(c, d, r);
            Add(e, a, c);
            Sub(a, a, c);
            Add(c, b, d);
            Sub(b, b, d);
            Square(d, e);
            Square(f, a);
            Mul(a, c, a);
            Mul(c, b, e);
            Add(e, a, c);
            Sub(a, a, c);
            Square(b, a);
            Sub(c, d, f);
            Mul(a, c, Constant121665);
            Add(a, a, d);
            Mul(c, c, a);
            Mul(a, d, f);
            Mul(d, b, x);
            Square(b, e);
            Sel25519(a, b, r);
            Sel25519(c, d, r);
        }

        Inv25519(c, c);
        Mul(a, a, c);
        Pack25519(output, a);
        CryptographicOperations.ZeroMemory(z);
    }

    private static void Carry25519(long[] o)
    {
        for (int i = 0; i < 16; ++i)
        {
            o[i] += 1L << 16;
            long c = o[i] >> 16;
            o[(i + 1) * (i < 15 ? 1 : 0)] += (c - 1) + (37 * (c - 1) * (i == 15 ? 1 : 0));
            o[i] -= c << 16;
        }
    }

    private static void Sel25519(long[] p, long[] q, long b)
    {
        long c = ~(b - 1);
        for (int i = 0; i < 16; ++i)
        {
            long t = c & (p[i] ^ q[i]);
            p[i] ^= t;
            q[i] ^= t;
        }
    }

    private static void Pack25519(Span<byte> o, long[] n)
    {
        long[] m = new long[16];
        long[] t = new long[16];
        Array.Copy(n, t, 16);
        Carry25519(t);
        Carry25519(t);
        Carry25519(t);
        for (int j = 0; j < 2; ++j)
        {
            m[0] = t[0] - 0xFFED;
            for (int i = 1; i < 15; ++i)
            {
                m[i] = t[i] - 0xFFFF - ((m[i - 1] >> 16) & 1);
                m[i - 1] &= 0xFFFF;
            }

            m[15] = t[15] - 0x7FFF - ((m[14] >> 16) & 1);
            long b = (m[15] >> 16) & 1;
            m[14] &= 0xFFFF;
            Sel25519(t, m, 1 - b);
        }

        for (int i = 0; i < 16; ++i)
        {
            o[2 * i] = (byte)(t[i] & 0xFF);
            o[(2 * i) + 1] = (byte)(t[i] >> 8);
        }
    }

    private static void Unpack25519(long[] o, ReadOnlySpan<byte> n)
    {
        for (int i = 0; i < 16; ++i)
        {
            o[i] = n[2 * i] + ((long)n[(2 * i) + 1] << 8);
        }

        o[15] &= 0x7FFF;
    }

    private static void Add(long[] o, long[] a, long[] b)
    {
        for (int i = 0; i < 16; ++i)
        {
            o[i] = a[i] + b[i];
        }
    }

    private static void Sub(long[] o, long[] a, long[] b)
    {
        for (int i = 0; i < 16; ++i)
        {
            o[i] = a[i] - b[i];
        }
    }

    private static void Mul(long[] o, long[] a, long[] b)
    {
        Span<long> t = stackalloc long[31];
        for (int i = 0; i < 16; ++i)
        {
            for (int j = 0; j < 16; ++j)
            {
                t[i + j] += a[i] * b[j];
            }
        }

        for (int i = 0; i < 15; ++i)
        {
            t[i] += 38 * t[i + 16];
        }

        for (int i = 0; i < 16; ++i)
        {
            o[i] = t[i];
        }

        Carry25519(o);
        Carry25519(o);
    }

    private static void Square(long[] o, long[] a)
    {
        Mul(o, a, a);
    }

    private static void Inv25519(long[] o, long[] i)
    {
        long[] c = new long[16];
        Array.Copy(i, c, 16);
        for (int a = 253; a >= 0; --a)
        {
            Square(c, c);
            if (a != 2 && a != 4)
            {
                Mul(c, c, i);
            }
        }

        Array.Copy(c, o, 16);
    }
}
