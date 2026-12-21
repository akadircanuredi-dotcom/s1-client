// <copyright file="VeyloraClientPacketEncryptor.cs" company="MUnique">
// Licensed under the MIT License. See LICENSE file in the project root for full license information.
// </copyright>

namespace MUnique.Client.Library;

using System;
using System.Buffers;
using System.Collections.Generic;
using System.IO.Pipelines;
using System.Threading;
using System.Threading.Tasks;
using MUnique.OpenMU.Network;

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

    /// <summary>Initializes a new instance of the <see cref="VeyloraClientPacketEncryptor"/> class.</summary>
    /// <param name="target">The raw socket pipe writer.</param>
    /// <param name="session">The shared crypto session.</param>
    public VeyloraClientPacketEncryptor(PipeWriter target, VeyloraClientPacketCryptoSession session)
    {
        this._target = target;
        this._session = session;
        _ = this.PumpAsync().ConfigureAwait(false);
    }

    /// <inheritdoc/>
    public PipeWriter Writer => this._pipe.Writer;

    /// <summary>Starts buffering outbound packets and transmits ClientHello on the raw pipe.</summary>
    /// <param name="clientHello">The 58-byte ClientHello frame.</param>
    /// <returns>The task.</returns>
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

    /// <summary>Flushes packets buffered during handshake inside AEAD encryption.</summary>
    /// <returns>The task.</returns>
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
