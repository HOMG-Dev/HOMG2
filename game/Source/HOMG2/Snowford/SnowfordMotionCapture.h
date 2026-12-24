#pragma once

#include "CoreMinimal.h"
#include "Containers/Queue.h"

#if WITH_EDITOR

class ISlateViewportProvider;
class IImageWriteQueue;
class SWindow;
class UWorld;

/** Opt-in, bounded viewport capture used by Snowford's motion review tools. */
class FSnowfordMotionCapture final
{
public:
	FSnowfordMotionCapture();
	~FSnowfordMotionCapture();

	void Start(UWorld* InWorld);
	uint64 Request(uint64 EngineFrame, double BattleTime, int32 ShotSequence);
	void Tick();
	void Stop(bool bFlushRenderCommands);
	bool IsEnabled() const { return bEnabled; }

private:
	struct FReadback;
	struct FRunState;
	struct FFramePayload
	{
		uint64 Sample = 0;
		uint64 EngineFrame = 0;
		double BattleTime = 0.0;
		int32 ShotSequence = 0;
	};
	struct FReadyFrame
	{
		FFramePayload Payload;
		FIntPoint Size = FIntPoint::ZeroValue;
		TArray64<FColor> Pixels;
		bool bValid = false;
		bool bMissedPresentation = false;
	};
	struct FPendingWrite
	{
		uint64 Sample = 0;
		TFuture<bool> Future;
	};

	void DrainFrames();
	void OnBackBufferReadyToPresent(SWindow& SlateWindow, ISlateViewportProvider& ViewportProvider);
	void OnFrameReady(int32 SurfaceIndex, FColor* ColorBuffer, int32 Width, int32 Height);
	void DrainPendingReadback_RenderThread();
	void PollWrites();
	void StopCapturing(bool bFlushRenderCommands);
	void SealRun();
	bool IsInsideWindow(double BattleTime) const;
	bool EnsureCaptureHook();

	TArray<TUniquePtr<FReadback>> Surfaces;
	TArray<FFramePayload> SurfacePayloads;
	TArray<uint8> SurfaceHasPayload;
	TUniquePtr<FReadback> DrainSurface;
	// These members are only read or written by the render thread after the
	// capture hook is installed. The game thread fences that state at shutdown.
	FTextureRHIRef LastBackBuffer_RenderThread;
	int32 NextSurfaceIndex_RenderThread = 0;
	int32 PendingSurfaceIndex_RenderThread = INDEX_NONE;
	TOptional<FFramePayload> RequestedFrame_RenderThread;
	TQueue<FReadyFrame, EQueueMode::Mpsc> ReadyFrames;
	FDelegateHandle BackBufferReadyHandle;
	SWindow* TargetWindowPtr = nullptr;
	TWeakObjectPtr<UWorld> World;
	IImageWriteQueue* WriteQueue = nullptr;
	TSharedPtr<FRunState, ESPMode::ThreadSafe> RunState;
	TArray<FVector2D> Windows;
	TArray<FPendingWrite> PendingWrites;
	FString Folder;
	int32 PendingReadbacks = 0;
	// Cover the first hook-warmup frame while the initial GPU readback becomes available.
	int32 MaxPendingReadbacks = 3;
	int32 MaxPendingWrites = 8;
	bool bConfigured = false;
	bool bEnabled = false;
	bool bStopping = false;
	bool bSealed = false;
	bool bCaptureGeometryLogged = false;
};

#endif // WITH_EDITOR
