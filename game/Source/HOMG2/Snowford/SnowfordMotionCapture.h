#pragma once

#include "CoreMinimal.h"

#if WITH_EDITOR

class FFrameGrabber;
class IConsoleVariable;
class IImageWriteQueue;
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
	struct FRunState;
	struct FPendingWrite
	{
		uint64 Sample = 0;
		TFuture<bool> Future;
	};

	void DrainFrames();
	void PollWrites();
	void StopCapturing(bool bFlushRenderCommands);
	void SealRun();
	void RestoreFrameLatency();
	bool IsInsideWindow(double BattleTime) const;
	bool EnsureGrabber();

	TUniquePtr<FFrameGrabber> Grabber;
	TWeakObjectPtr<UWorld> World;
	IImageWriteQueue* WriteQueue = nullptr;
	IConsoleVariable* FrameLatencyVariable = nullptr;
	TSharedPtr<FRunState, ESPMode::ThreadSafe> RunState;
	TArray<FVector2D> Windows;
	TArray<FPendingWrite> PendingWrites;
	FString Folder;
	int32 PendingReadbacks = 0;
	int32 MaxPendingReadbacks = 2;
	int32 MaxPendingWrites = 8;
	int32 PreviousFrameLatency = 0;
	EConsoleVariableFlags PreviousFrameLatencyPriority = ECVF_SetByConstructor;
	bool bConfigured = false;
	bool bEnabled = false;
	bool bStopping = false;
	bool bSealed = false;
	bool bLatencyOverridden = false;
};

#endif // WITH_EDITOR
