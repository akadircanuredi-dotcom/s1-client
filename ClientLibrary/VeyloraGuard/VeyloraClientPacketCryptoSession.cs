// <copyright file="VeyloraClientPacketCryptoSession.cs" company="MUnique">
// Licensed under the MIT License. See LICENSE file in the project root for full license information.
// </copyright>

namespace MUnique.Client.Library;

using System;
using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;

/// <summary>
/// Client-side VLP1 transport packet encryption (X25519 ECDH authenticated with HMAC-SHA256,
/// HKDF-SHA256 key derivation, AES-256-GCM AEAD, and strictly increasing 64-bit sequence numbers).
/// Matches <c>MUnique.OpenMU.Network.VeyloraPacketCryptoSession</c> byte-for-byte.
/// </summary>
internal sealed class VeyloraClientPacketCryptoSession : IDisposable
{
    /// <summary>Wire magic byte for VLP1 handshake and encrypted frames.</summary>
    public const byte FrameMagic = 0xFD;

    /// <summary>Frame type for ClientHello.</summary>
    public const byte FrameClientHello = 0x01;

    /// <summary>Frame type for ServerHello.</summary>
    public const byte FrameServerHello = 0x02;

    /// <summary>Frame type for AEAD encrypted data.</summary>
    public const byte FrameEncryptedData = 0x03;

    /// <summary>Length of a ClientHello frame in bytes.</summary>
    public const int ClientHelloLength = 2 + VeyloraX25519.KeyLength + NoncePartLength + KeyHintLength;

    /// <summary>Length of a ServerHello frame in bytes.</summary>
    public const int ServerHelloLength = 2 + VeyloraX25519.KeyLength + NoncePartLength + AuthMacLength;

    /// <summary>Length of each peer's random nonce contribution.</summary>
    public const int NoncePartLength = 16;

    /// <summary>Length of the key rotation hint.</summary>
    public const int KeyHintLength = 8;

    /// <summary>Length of the HMAC-SHA256 server auth tag.</summary>
    public const int AuthMacLength = 32;

    /// <summary>Length of the AEAD frame header used as AAD.</summary>
    public const int DataHeaderLength = 12;

    /// <summary>Length of the AES-256-GCM tag.</summary>
    public const int TagLength = 16;

    /// <summary>Length of the AES-256-GCM nonce.</summary>
    public const int GcmNonceLength = 12;

    /// <summary>Maximum plaintext payload per encrypted frame.</summary>
    public const int MaxPlaintextLength = 16384;

    /// <summary>Direction identifier for client-to-server traffic.</summary>
    public const byte DirectionClientToServer = 0x01;

    /// <summary>Direction identifier for server-to-client traffic.</summary>
    public const byte DirectionServerToClient = 0x02;

    /// <summary>Packet code for VLP1 capability advertisement.</summary>
    public const byte CapabilityPacketCode = 0xFA;

    /// <summary>Sub-code for VLP1 capability advertisement.</summary>
    public const byte CapabilitySubCode = 0x03;

    private static readonly byte[] KeyHintDomain = Encoding.ASCII.GetBytes("VLP1-KEY");
    private static readonly byte[] ServerAuthDomain = Encoding.ASCII.GetBytes("VLP1-SRV");
    private static readonly byte[] InfoClientToServer = Encoding.ASCII.GetBytes("VLP1-C2S");
    private static readonly byte[] InfoServerToClient = Encoding.ASCII.GetBytes("VLP1-S2C");

    private readonly object _stateLock = new();
    private readonly byte[] _authKey;
    private AesGcm? _sendCipher;
    private AesGcm? _recvCipher;
    private ulong _sendSeq;
    private ulong _expectedRecvSeq;
    private bool _isEncrypted;
    private bool _handshakeStarted;
    private bool _disposed;
    private byte[]? _clientPrivateKey;
    private byte[]? _clientPublicKey;
    private byte[]? _clientNonce;
    private byte[]? _clientKeyHint;

    /// <summary>Initializes a new instance of the <see cref="VeyloraClientPacketCryptoSession"/> class.</summary>
    /// <param name="authKey">Shared VeyloraGuard authentication key.</param>
    public VeyloraClientPacketCryptoSession(byte[] authKey)
    {
        this._authKey = (byte[])authKey.Clone();
    }

    /// <summary>Gets a value indicating whether AEAD encryption is active.</summary>
    public bool IsEncrypted
    {
        get
        {
            lock (this._stateLock)
            {
                return this._isEncrypted;
            }
        }
    }

    /// <summary>Gets a value indicating whether ClientHello was sent and ServerHello is pending.</summary>
    public bool IsHandshakePending
    {
        get
        {
            lock (this._stateLock)
            {
                return this._handshakeStarted && !this._isEncrypted;
            }
        }
    }

    /// <summary>Builds a ClientHello frame and keeps ephemeral secrets until ServerHello arrives.</summary>
    /// <returns>The 58-byte ClientHello frame.</returns>
    public byte[] CreateClientHello()
    {
        var priv = VeyloraX25519.GeneratePrivateKey();
        var pub = VeyloraX25519.GetPublicKey(priv);
        var nonce = RandomNumberGenerator.GetBytes(NoncePartLength);
        byte[] hint;
        lock (this._stateLock)
        {
            if (this._handshakeStarted)
            {
                throw new InvalidOperationException("Handshake already started.");
            }

            hint = ComputeKeyHint(this._authKey);
            this._handshakeStarted = true;
            this._clientPrivateKey = priv;
            this._clientPublicKey = pub;
            this._clientNonce = nonce;
            this._clientKeyHint = hint;
        }

        var frame = new byte[ClientHelloLength];
        frame[0] = FrameMagic;
        frame[1] = FrameClientHello;
        pub.CopyTo(frame, 2);
        nonce.CopyTo(frame, 2 + VeyloraX25519.KeyLength);
        hint.CopyTo(frame, 2 + VeyloraX25519.KeyLength + NoncePartLength);
        return frame;
    }

    /// <summary>Verifies ServerHello, computes the shared secret, derives traffic keys, and arms AEAD.</summary>
    /// <param name="frame">The 82-byte ServerHello frame.</param>
    /// <param name="error">Outputs an error description on failure.</param>
    /// <returns><c>true</c> if handshake succeeded; otherwise, <c>false</c>.</returns>
    public bool TryProcessServerHello(ReadOnlySpan<byte> frame, out string error)
    {
        error = string.Empty;
        if (frame.Length != ServerHelloLength || frame[0] != FrameMagic || frame[1] != FrameServerHello)
        {
            error = "Malformed ServerHello frame.";
            return false;
        }

        byte[]? priv;
        byte[]? clientPub;
        byte[]? clientNonce;
        byte[]? keyHint;
        lock (this._stateLock)
        {
            if (!this._handshakeStarted || this._isEncrypted)
            {
                error = "Unexpected ServerHello frame.";
                return false;
            }

            priv = this._clientPrivateKey;
            clientPub = this._clientPublicKey;
            clientNonce = this._clientNonce;
            keyHint = this._clientKeyHint;
        }

        if (priv is null || clientPub is null || clientNonce is null || keyHint is null)
        {
            error = "Missing client handshake state.";
            return false;
        }

        var serverPub = frame.Slice(2, VeyloraX25519.KeyLength);
        var serverNonce = frame.Slice(2 + VeyloraX25519.KeyLength, NoncePartLength);
        var receivedMac = frame.Slice(2 + VeyloraX25519.KeyLength + NoncePartLength, AuthMacLength);
        var expectedMac = ComputeServerAuthMac(this._authKey, clientPub, clientNonce, serverPub, serverNonce, keyHint);
        if (!CryptographicOperations.FixedTimeEquals(expectedMac, receivedMac))
        {
            error = "ServerHello HMAC verification failed.";
            this.ClearSecrets();
            return false;
        }

        Span<byte> shared = stackalloc byte[VeyloraX25519.KeyLength];
        try
        {
            if (!VeyloraX25519.TryComputeSharedSecret(priv, serverPub, shared))
            {
                error = "Invalid server ephemeral X25519 public key.";
                return false;
            }

            if (!AesGcm.IsSupported)
            {
                error = "AES-256-GCM is not supported on this platform.";
                return false;
            }

            Span<byte> salt = stackalloc byte[NoncePartLength * 2];
            clientNonce.CopyTo(salt);
            serverNonce.CopyTo(salt[NoncePartLength..]);
            Span<byte> c2sKey = stackalloc byte[32];
            Span<byte> s2cKey = stackalloc byte[32];
            HKDF.DeriveKey(HashAlgorithmName.SHA256, shared, c2sKey, salt, InfoClientToServer);
            HKDF.DeriveKey(HashAlgorithmName.SHA256, shared, s2cKey, salt, InfoServerToClient);

            lock (this._stateLock)
            {
                ObjectDisposedException.ThrowIf(this._disposed, this);
                this._sendCipher = new AesGcm(c2sKey, TagLength);
                this._recvCipher = new AesGcm(s2cKey, TagLength);
                this._sendSeq = 0;
                this._expectedRecvSeq = 0;
                this._isEncrypted = true;
            }

            CryptographicOperations.ZeroMemory(c2sKey);
            CryptographicOperations.ZeroMemory(s2cKey);
            return true;
        }
        finally
        {
            CryptographicOperations.ZeroMemory(shared);
            this.ClearSecrets();
        }
    }

    /// <summary>Encrypts a plaintext payload chunk into a VLP1 AEAD frame.</summary>
    /// <param name="plaintext">The plaintext bytes.</param>
    /// <returns>The framed ciphertext and tag.</returns>
    public byte[] EncryptFrame(ReadOnlySpan<byte> plaintext)
    {
        var frame = new byte[DataHeaderLength + plaintext.Length + TagLength];
        Span<byte> nonce = stackalloc byte[GcmNonceLength];
        lock (this._stateLock)
        {
            ObjectDisposedException.ThrowIf(this._disposed, this);
            if (!this._isEncrypted || this._sendCipher is null)
            {
                throw new InvalidOperationException("Encryption is not active.");
            }

            ulong seq = this._sendSeq++;
            frame[0] = FrameMagic;
            frame[1] = FrameEncryptedData;
            BinaryPrimitives.WriteUInt16LittleEndian(frame.AsSpan(2), (ushort)plaintext.Length);
            BinaryPrimitives.WriteUInt64LittleEndian(frame.AsSpan(4), seq);
            BuildNonce(nonce, DirectionClientToServer, seq);
            this._sendCipher.Encrypt(
                nonce,
                plaintext,
                frame.AsSpan(DataHeaderLength, plaintext.Length),
                frame.AsSpan(DataHeaderLength + plaintext.Length, TagLength),
                frame.AsSpan(0, DataHeaderLength));
        }

        return frame;
    }

    /// <summary>Decrypts a complete VLP1 AEAD frame and validates its strictly increasing sequence number.</summary>
    /// <param name="frame">The frame bytes.</param>
    /// <param name="plaintext">Outputs decrypted bytes on success.</param>
    /// <param name="error">Outputs error details on failure.</param>
    /// <returns><c>true</c> if valid; otherwise, <c>false</c>.</returns>
    public bool TryDecryptFrame(ReadOnlySpan<byte> frame, out byte[] plaintext, out string error)
    {
        plaintext = Array.Empty<byte>();
        error = string.Empty;
        if (frame.Length < DataHeaderLength + TagLength + 1 || frame[0] != FrameMagic || frame[1] != FrameEncryptedData)
        {
            error = "Malformed encrypted frame header.";
            return false;
        }

        ushort payloadLen = BinaryPrimitives.ReadUInt16LittleEndian(frame[2..]);
        if (payloadLen is 0 or > MaxPlaintextLength || frame.Length != DataHeaderLength + payloadLen + TagLength)
        {
            error = "Invalid encrypted frame length.";
            return false;
        }

        ulong seq = BinaryPrimitives.ReadUInt64LittleEndian(frame[4..]);
        var output = new byte[payloadLen];
        Span<byte> nonce = stackalloc byte[GcmNonceLength];
        lock (this._stateLock)
        {
            if (this._disposed || !this._isEncrypted || this._recvCipher is null)
            {
                error = "Encryption is not active.";
                return false;
            }

            if (seq != this._expectedRecvSeq)
            {
                error = $"Unexpected server packet sequence number (got {seq}, expected {this._expectedRecvSeq}).";
                return false;
            }

            BuildNonce(nonce, DirectionServerToClient, seq);
            try
            {
                this._recvCipher.Decrypt(
                    nonce,
                    frame.Slice(DataHeaderLength, payloadLen),
                    frame.Slice(DataHeaderLength + payloadLen, TagLength),
                    output,
                    frame[..DataHeaderLength]);
            }
            catch (CryptographicException)
            {
                error = "AEAD authentication failed on server packet.";
                return false;
            }

            this._expectedRecvSeq++;
        }

        plaintext = output;
        return true;
    }

    /// <inheritdoc/>
    public void Dispose()
    {
        lock (this._stateLock)
        {
            if (this._disposed)
            {
                return;
            }

            this._disposed = true;
            this._sendCipher?.Dispose();
            this._recvCipher?.Dispose();
            this._sendCipher = null;
            this._recvCipher = null;
            this.ClearSecretsCore();
            CryptographicOperations.ZeroMemory(this._authKey);
        }
    }

    private static void BuildNonce(Span<byte> nonce, byte direction, ulong seq)
    {
        nonce[0] = direction;
        nonce[1] = 0;
        nonce[2] = 0;
        nonce[3] = 0;
        BinaryPrimitives.WriteUInt64LittleEndian(nonce[4..], seq);
    }

    private static byte[] ComputeKeyHint(ReadOnlySpan<byte> key)
    {
        Span<byte> buf = stackalloc byte[KeyHintDomain.Length + key.Length];
        KeyHintDomain.CopyTo(buf);
        key.CopyTo(buf[KeyHintDomain.Length..]);
        Span<byte> hash = stackalloc byte[32];
        SHA256.HashData(buf, hash);
        return hash[..KeyHintLength].ToArray();
    }

    private static byte[] ComputeServerAuthMac(
        ReadOnlySpan<byte> authKey,
        ReadOnlySpan<byte> clientPub,
        ReadOnlySpan<byte> clientNonce,
        ReadOnlySpan<byte> serverPub,
        ReadOnlySpan<byte> serverNonce,
        ReadOnlySpan<byte> keyHint)
    {
        Span<byte> transcript = stackalloc byte[ServerAuthDomain.Length + (VeyloraX25519.KeyLength * 2) + (NoncePartLength * 2) + KeyHintLength];
        int offset = 0;
        ServerAuthDomain.CopyTo(transcript[offset..]);
        offset += ServerAuthDomain.Length;
        clientPub.CopyTo(transcript[offset..]);
        offset += VeyloraX25519.KeyLength;
        clientNonce.CopyTo(transcript[offset..]);
        offset += NoncePartLength;
        serverPub.CopyTo(transcript[offset..]);
        offset += VeyloraX25519.KeyLength;
        serverNonce.CopyTo(transcript[offset..]);
        offset += NoncePartLength;
        keyHint.CopyTo(transcript[offset..]);
        return HMACSHA256.HashData(authKey, transcript);
    }

    private void ClearSecrets()
    {
        lock (this._stateLock)
        {
            this.ClearSecretsCore();
        }
    }

    private void ClearSecretsCore()
    {
        if (this._clientPrivateKey is not null)
        {
            CryptographicOperations.ZeroMemory(this._clientPrivateKey);
            this._clientPrivateKey = null;
        }

        this._clientPublicKey = null;
        this._clientNonce = null;
        this._clientKeyHint = null;
    }
}
