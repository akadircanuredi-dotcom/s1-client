// <copyright file="VeyloraClientPacketCrypto.cs" company="MUnique">
// Licensed under the MIT License. See LICENSE file in the project root for full license information.
// </copyright>

namespace MUnique.Client.Library;

using System;
using System.Buffers;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO.Pipelines;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using MUnique.OpenMU.Network;

/// <summary>
/// Client-side VLP1 transport packet encryption (X25519 ECDH authenticated with HMAC-SHA256,
/// HKDF-SHA256 key derivation, AES-256-GCM AEAD, and strictly increasing 64-bit sequence numbers).
/// Matches <c>MUnique.OpenMU.Network.VeyloraPacketCryptoSession</c> byte-for-byte.
/// </summary>
internal sealed class VeyloraClientPacketCryptoSession : IDisposable
{
    public const byte FrameMagic = 0xFD;
    public const byte FrameClientHello = 0x01;
    public const byte FrameServerHello = 0x02;
    public const byte FrameEncryptedData = 0x03;
    public const int ClientHelloLength = 2 + VeyloraX25519.KeyLength + NoncePartLength + KeyHintLength;
    public const int ServerHelloLength = 2 + VeyloraX25519.KeyLength + NoncePartLength + AuthMacLength;
    public const int NoncePartLength = 16;
    public const int KeyHintLength = 8;
    public const int AuthMacLength = 32;
    public const int DataHeaderLength = 12;
    public const int TagLength = 16;
    public const int GcmNonceLength = 12;
    public const int MaxPlaintextLength = 16384;
    public const byte DirectionClientToServer = 0x01;
    public const byte DirectionServerToClient = 0x02;
    public const byte CapabilityPacketCode = 0xFA;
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

    public bool TryDecryptFrame(ReadOnlySpan<byte> frame, out byte[] plaintext, out string error)
    {
        plaintext = [];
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

/// <summary>Client-side pipelined encryptor wrapping the raw <see cref="PipeWriter"/>.</summary>
internal sealed class VeyloraClientPacketEncryptor : IPipelinedEncryptor
{
    private const int MaxPendingPlaintextBytes = 256 * 1024;
    private readonly Pipe _pipe = new();
    private readonly PipeWriter _target;
    private readonly VeyloraClientPacketCryptoSession _session;
    private readonly SemaphoreSlim _writeLock = new(1, 1);
    private readonly List<byte[]> _pending = new();
    private int _pendingBytes;
    private bool _bufferingForHandshake;

    public VeyloraClientPacketEncryptor(PipeWriter target, VeyloraClientPacketCryptoSession session)
    {
        this._target = target;
        this._session = session;
        _ = this.PumpAsync().ConfigureAwait(false);
    }

    public PipeWriter Writer => this._pipe.Writer;

    public async ValueTask SendClientHelloAndBufferAsync(byte[] clientHello)
    {
        await this._writeLock.WaitAsync().ConfigureAwait(false);
        try
        {
            this._bufferingForHandshake = true;
            await this.WriteRawAsync(clientHello).ConfigureAwait(false);
        }
        finally
        {
            this._writeLock.Release();
        }
    }

    public async ValueTask FlushBufferedAfterHandshakeAsync()
    {
        await this._writeLock.WaitAsync().ConfigureAwait(false);
        try
        {
            this._bufferingForHandshake = false;
            foreach (var chunk in this._pending)
            {
                await this.WriteEncryptedChunksAsync(chunk).ConfigureAwait(false);
            }

            this._pending.Clear();
            this._pendingBytes = 0;
        }
        finally
        {
            this._writeLock.Release();
        }
    }

    private async Task PumpAsync()
    {
        Exception? completionError = null;
        try
        {
            while (true)
            {
                var result = await this._pipe.Reader.ReadAsync().ConfigureAwait(false);
                var buffer = result.Buffer;
                if (!buffer.IsEmpty)
                {
                    var data = buffer.IsSingleSegment ? buffer.FirstSpan.ToArray() : buffer.ToArray();
                    this._pipe.Reader.AdvanceTo(buffer.End);
                    await this._writeLock.WaitAsync().ConfigureAwait(false);
                    try
                    {
                        if (this._session.IsEncrypted)
                        {
                            await this.WriteEncryptedChunksAsync(data).ConfigureAwait(false);
                        }
                        else if (this._bufferingForHandshake)
                        {
                            if (this._pendingBytes + data.Length > MaxPendingPlaintextBytes)
                            {
                                throw new InvalidOperationException("Handshake outbound buffer exceeded limit.");
                            }

                            this._pending.Add(data);
                            this._pendingBytes += data.Length;
                        }
                        else
                        {
                            await this.WriteRawAsync(data).ConfigureAwait(false);
                        }
                    }
                    finally
                    {
                        this._writeLock.Release();
                    }
                }
                else
                {
                    this._pipe.Reader.AdvanceTo(buffer.End);
                }

                if (result.IsCanceled || result.IsCompleted)
                {
                    break;
                }
            }
        }
        catch (Exception ex)
        {
            completionError = ex;
        }
        finally
        {
            await this._pipe.Reader.CompleteAsync(completionError).ConfigureAwait(false);
            await this._target.CompleteAsync(completionError).ConfigureAwait(false);
        }
    }

    private async ValueTask WriteEncryptedChunksAsync(byte[] plaintext)
    {
        int offset = 0;
        while (offset < plaintext.Length)
        {
            int count = Math.Min(VeyloraClientPacketCryptoSession.MaxPlaintextLength, plaintext.Length - offset);
            var frame = this._session.EncryptFrame(plaintext.AsSpan(offset, count));
            await this.WriteRawAsync(frame).ConfigureAwait(false);
            offset += count;
        }
    }

    private async ValueTask WriteRawAsync(ReadOnlyMemory<byte> bytes)
    {
        bytes.Span.CopyTo(this._target.GetSpan(bytes.Length));
        this._target.Advance(bytes.Length);
        await this._target.FlushAsync().ConfigureAwait(false);
    }
}

/// <summary>Client-side pipelined decryptor wrapping the raw <see cref="PipeReader"/>.</summary>
internal sealed class VeyloraClientPacketDecryptor : IPipelinedDecryptor
{
    private readonly Pipe _pipe = new();
    private readonly PipeReader _source;
    private readonly VeyloraClientPacketCryptoSession _session;
    private readonly VeyloraClientPacketEncryptor _encryptor;

    public VeyloraClientPacketDecryptor(
        PipeReader source,
        VeyloraClientPacketCryptoSession session,
        VeyloraClientPacketEncryptor encryptor)
    {
        this._source = source;
        this._session = session;
        this._encryptor = encryptor;
        _ = this.PumpAsync().ConfigureAwait(false);
    }

    public PipeReader Reader => this._pipe.Reader;

    private async Task PumpAsync()
    {
        Exception? completionError = null;
        try
        {
            while (true)
            {
                var result = await this._source.ReadAsync().ConfigureAwait(false);
                var buffer = result.Buffer;
                bool fatal = false;

                while (buffer.Length > 0)
                {
                    var outcome = this._session.IsEncrypted
                        ? await this.TryConsumeEncryptedFrameAsync(buffer).ConfigureAwait(false)
                        : await this.TryConsumePlaintextOrHandshakeAsync(buffer).ConfigureAwait(false);

                    if (outcome.NeedMore)
                    {
                        break;
                    }

                    if (!outcome.Ok)
                    {
                        ManagedLog.Write(ManagedLog.Level.Error, $"NET: VLP1 crypto error: {outcome.Error}");
                        completionError = new InvalidOperationException(outcome.Error);
                        fatal = true;
                        break;
                    }

                    buffer = buffer.Slice(buffer.GetPosition(outcome.Consumed));
                }

                this._source.AdvanceTo(buffer.Start, buffer.End);
                if (fatal || result.IsCanceled || result.IsCompleted)
                {
                    break;
                }
            }
        }
        catch (Exception ex)
        {
            completionError = ex;
        }
        finally
        {
            await this._source.CompleteAsync(completionError).ConfigureAwait(false);
            await this._pipe.Writer.CompleteAsync(completionError).ConfigureAwait(false);
            this._session.Dispose();
        }
    }

    private async ValueTask<ConsumeResult> TryConsumeEncryptedFrameAsync(ReadOnlySequence<byte> buffer)
    {
        if (buffer.Length < VeyloraClientPacketCryptoSession.DataHeaderLength)
        {
            return ConsumeResult.More();
        }

        Span<byte> hdr = stackalloc byte[VeyloraClientPacketCryptoSession.DataHeaderLength];
        buffer.Slice(0, VeyloraClientPacketCryptoSession.DataHeaderLength).CopyTo(hdr);
        if (hdr[0] != VeyloraClientPacketCryptoSession.FrameMagic || hdr[1] != VeyloraClientPacketCryptoSession.FrameEncryptedData)
        {
            return ConsumeResult.Fail("Unexpected non-AEAD frame from server.");
        }

        ushort payloadLen = BinaryPrimitives.ReadUInt16LittleEndian(hdr[2..]);
        if (payloadLen is 0 or > VeyloraClientPacketCryptoSession.MaxPlaintextLength)
        {
            return ConsumeResult.Fail("Invalid AEAD frame payload length.");
        }

        int totalLen = VeyloraClientPacketCryptoSession.DataHeaderLength + payloadLen + VeyloraClientPacketCryptoSession.TagLength;
        if (buffer.Length < totalLen)
        {
            return ConsumeResult.More();
        }

        byte[] frame = buffer.Slice(0, totalLen).ToArray();
        if (!this._session.TryDecryptFrame(frame, out var plaintext, out var decryptError))
        {
            return ConsumeResult.Fail(decryptError);
        }

        plaintext.CopyTo(this._pipe.Writer.GetSpan(plaintext.Length));
        this._pipe.Writer.Advance(plaintext.Length);
        await this._pipe.Writer.FlushAsync().ConfigureAwait(false);
        return ConsumeResult.Done(totalLen);
    }

    private async ValueTask<ConsumeResult> TryConsumePlaintextOrHandshakeAsync(ReadOnlySequence<byte> buffer)
    {
        Span<byte> firstBuf = stackalloc byte[1];
        buffer.Slice(0, 1).CopyTo(firstBuf);
        byte first = firstBuf[0];

        if (first == VeyloraClientPacketCryptoSession.FrameMagic)
        {
            if (buffer.Length < VeyloraClientPacketCryptoSession.ServerHelloLength)
            {
                return ConsumeResult.More();
            }

            byte[] frame = buffer.Slice(0, VeyloraClientPacketCryptoSession.ServerHelloLength).ToArray();
            if (!this._session.TryProcessServerHello(frame, out var error))
            {
                return ConsumeResult.Fail(error);
            }

            ManagedLog.Write(ManagedLog.Level.Info, "NET: VLP1 X25519 + AES-256-GCM packet encryption active.");
            await this._encryptor.FlushBufferedAfterHandshakeAsync().ConfigureAwait(false);
            return ConsumeResult.Done(VeyloraClientPacketCryptoSession.ServerHelloLength);
        }

        if (first is 0xC1 or 0xC3)
        {
            if (buffer.Length < 2)
            {
                return ConsumeResult.More();
            }

            Span<byte> hdr = stackalloc byte[2];
            buffer.Slice(0, 2).CopyTo(hdr);
            int len = hdr[1];
            if (len < 3)
            {
                return ConsumeResult.Fail($"Invalid plaintext packet length {len}.");
            }

            if (buffer.Length < len)
            {
                return ConsumeResult.More();
            }

            if (first == 0xC1 && len == 5)
            {
                Span<byte> cap = stackalloc byte[5];
                buffer.Slice(0, 5).CopyTo(cap);
                if (cap[2] == VeyloraClientPacketCryptoSession.CapabilityPacketCode
                    && cap[3] == VeyloraClientPacketCryptoSession.CapabilitySubCode
                    && cap[4] >= 1)
                {
                    if (!this._session.IsHandshakePending)
                    {
                        var hello = this._session.CreateClientHello();
                        await this._encryptor.SendClientHelloAndBufferAsync(hello).ConfigureAwait(false);
                    }

                    return ConsumeResult.Done(5);
                }
            }

            await this.ForwardPlaintextAsync(buffer.Slice(0, len)).ConfigureAwait(false);
            return ConsumeResult.Done(len);
        }

        if (first is 0xC2 or 0xC4)
        {
            if (buffer.Length < 3)
            {
                return ConsumeResult.More();
            }

            Span<byte> hdr = stackalloc byte[3];
            buffer.Slice(0, 3).CopyTo(hdr);
            int len = (hdr[1] << 8) | hdr[2];
            if (len < 4)
            {
                return ConsumeResult.Fail($"Invalid plaintext packet length {len}.");
            }

            if (buffer.Length < len)
            {
                return ConsumeResult.More();
            }

            await this.ForwardPlaintextAsync(buffer.Slice(0, len)).ConfigureAwait(false);
            return ConsumeResult.Done(len);
        }

        await this.ForwardPlaintextAsync(buffer.Slice(0, 1)).ConfigureAwait(false);
        return ConsumeResult.Done(1);
    }

    private async ValueTask ForwardPlaintextAsync(ReadOnlySequence<byte> packet)
    {
        int len = (int)packet.Length;
        var span = this._pipe.Writer.GetSpan(len);
        packet.CopyTo(span);
        this._pipe.Writer.Advance(len);
        await this._pipe.Writer.FlushAsync().ConfigureAwait(false);
    }

    private readonly struct ConsumeResult
    {
        public bool Ok { get; init; }

        public bool NeedMore { get; init; }

        public int Consumed { get; init; }

        public string Error { get; init; }

        public static ConsumeResult More() => new() { NeedMore = true, Error = string.Empty };

        public static ConsumeResult Done(int consumed) => new() { Ok = true, Consumed = consumed, Error = string.Empty };

        public static ConsumeResult Fail(string error) => new() { Ok = false, Error = error };
    }
}
