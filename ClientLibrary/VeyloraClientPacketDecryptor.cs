// <copyright file="VeyloraClientPacketDecryptor.cs" company="MUnique">
// Licensed under the MIT License. See LICENSE file in the project root for full license information.
// </copyright>

namespace MUnique.Client.Library;

using System;
using System.Buffers;
using System.Buffers.Binary;
using System.IO.Pipelines;
using System.Threading.Tasks;
using MUnique.OpenMU.Network;

/// <summary>Client-side pipelined decryptor wrapping the raw <see cref="PipeReader"/>.</summary>
internal sealed class VeyloraClientPacketDecryptor : IPipelinedDecryptor
{
    private readonly Pipe _pipe = new();
    private readonly PipeReader _source;
    private readonly VeyloraClientPacketCryptoSession _session;
    private readonly VeyloraClientPacketEncryptor _encryptor;

    /// <summary>Initializes a new instance of the <see cref="VeyloraClientPacketDecryptor"/> class.</summary>
    /// <param name="source">The raw socket pipe reader.</param>
    /// <param name="session">The shared crypto session.</param>
    /// <param name="encryptor">The paired encryptor.</param>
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

    /// <inheritdoc/>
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
