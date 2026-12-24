#include "Snowford/SnowfordMotionCapture.h"

#if WITH_EDITOR

#include "Engine/GameViewportClient.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "ImageWriteQueue.h"
#include "ImageWriteTask.h"
#include "FrameGrabber.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "RenderingThread.h"
#include "Slate/SceneViewport.h"
#include "Widgets/SViewport.h"

namespace
{
const FIntPoint MotionCaptureSize(640, 360);
constexpr int32 MotionJpegQuality = 90;

struct FSnowfordMotionFramePayload final : IFramePayload
{
	FSnowfordMotionFramePayload(uint64 InSample, uint64 InEngineFrame, double InBattleTime, int32 InShotSequence)
		: Sample(InSample), EngineFrame(InEngineFrame), BattleTime(InBattleTime), ShotSequence(InShotSequence)
	{
	}

	uint64 Sample;
	uint64 EngineFrame;
	double BattleTime;
	int32 ShotSequence;
};

FString CsvField(const FString& Value)
{
	if (!Value.Contains(TEXT(",")) && !Value.Contains(TEXT("\"")) &&
		!Value.Contains(TEXT("\r")) && !Value.Contains(TEXT("\n")))
	{
		return Value;
	}
	FString Escaped = Value;
	Escaped.ReplaceInline(TEXT("\""), TEXT("\"\""));
	return FString::Printf(TEXT("\"%s\""), *Escaped);
}

void LogMotionDrop(uint64 Sample, uint64 EngineFrame, double BattleTime, int32 ShotSequence,
	const TCHAR* Reason)
{
	UE_LOG(LogTemp, Warning,
		TEXT("SnowfordDirector motion_drop sample=%llu frame=%llu t=%.6f seq=%d reason=%s"),
		static_cast<unsigned long long>(Sample), static_cast<unsigned long long>(EngineFrame),
		BattleTime, ShotSequence, Reason);
}
}

struct FSnowfordMotionCapture::FRunState
{
	struct FSample
	{
		uint64 Sample = 0;
		uint64 EngineFrame = 0;
		double BattleTime = 0.0;
		int32 ShotSequence = 0;
		int32 Width = 0;
		int32 Height = 0;
		FString Filename;
		FString Status = TEXT("requested");
		FString Detail;
	};

	TArray<FSample> Samples;
	TMap<uint64, int32> SampleIndices;
	uint64 NextSample = 0;
	int32 DroppedReadbacks = 0;
	int32 DroppedWrites = 0;
	int32 MissingReadbacks = 0;
	int32 Written = 0;
	int32 WriteFailures = 0;
};

FSnowfordMotionCapture::FSnowfordMotionCapture() = default;

FSnowfordMotionCapture::~FSnowfordMotionCapture()
{
	Stop(false);
}

void FSnowfordMotionCapture::Start(UWorld* InWorld)
{
	if (bConfigured)
	{
		return;
	}
	bConfigured = true;
	World = InWorld;
	if (!InWorld)
	{
		UE_LOG(LogTemp, Error, TEXT("SnowfordDirector motion capture disabled: no game world"));
		return;
	}

	FString Value;
	if (!FParse::Value(FCommandLine::Get(), TEXT("SnowfordMotionWindows="), Value))
	{
		return;
	}

	TArray<FString> Ranges;
	Value.ParseIntoArray(Ranges, TEXT("+"), true);
	for (const FString& Range : Ranges)
	{
		FString From;
		FString To;
		if (!Range.Split(TEXT("-"), &From, &To) || !From.IsNumeric() || !To.IsNumeric())
		{
			UE_LOG(LogTemp, Warning, TEXT("SnowfordDirector motion: invalid window '%s'"), *Range);
			continue;
		}

		const double Begin = FCString::Atod(*From);
		const double End = FCString::Atod(*To);
		if (!FMath::IsFinite(Begin) || !FMath::IsFinite(End) || Begin < 0.0 || End <= Begin)
		{
			UE_LOG(LogTemp, Warning, TEXT("SnowfordDirector motion: invalid window '%s'"), *Range);
			continue;
		}
		Windows.Emplace(Begin, End);
	}

	if (Windows.IsEmpty())
	{
		UE_LOG(LogTemp, Error, TEXT("SnowfordDirector motion capture disabled: expected -SnowfordMotionWindows=5-16+37-43"));
		return;
	}
	if (!FParse::Param(FCommandLine::Get(), TEXT("SnowfordDirectorTrace")))
	{
		UE_LOG(LogTemp, Error,
			TEXT("SnowfordDirector motion capture disabled: add -SnowfordDirectorTrace to pair images with camera records"));
		return;
	}

	Windows.Sort([](const FVector2D& A, const FVector2D& B) { return A.X < B.X; });
	RunState = MakeShared<FRunState, ESPMode::ThreadSafe>();
	Folder = FPaths::ConvertRelativePathToFull(
		FPaths::ProjectSavedDir() / TEXT("Snowford/Motion") / FGuid::NewGuid().ToString(EGuidFormats::Digits));
	if (!IFileManager::Get().MakeDirectory(*Folder, true))
	{
		UE_LOG(LogTemp, Error, TEXT("SnowfordDirector motion capture disabled: cannot create %s"), *Folder);
		RunState.Reset();
		return;
	}

	if (!FModuleManager::Get().LoadModule(TEXT("MovieSceneCapture")))
	{
		UE_LOG(LogTemp, Error, TEXT("SnowfordDirector motion capture disabled: MovieSceneCapture module unavailable"));
		RunState.Reset();
		return;
	}
	WriteQueue = &FModuleManager::Get().LoadModuleChecked<IImageWriteQueueModule>(TEXT("ImageWriteQueue")).GetWriteQueue();
	bEnabled = true;
	UE_LOG(LogTemp, Display,
		TEXT("SnowfordDirector motion_start folder=%s windows=%s size=%dx%d format=jpg quality=%d pending_readbacks=%d pending_writes=%d"),
		*Folder, *Value, MotionCaptureSize.X, MotionCaptureSize.Y, MotionJpegQuality,
		MaxPendingReadbacks, MaxPendingWrites);
}

bool FSnowfordMotionCapture::IsInsideWindow(double BattleTime) const
{
	return Windows.ContainsByPredicate([BattleTime](const FVector2D& Window)
	{
		return BattleTime >= Window.X && BattleTime < Window.Y;
	});
}

bool FSnowfordMotionCapture::EnsureGrabber()
{
	if (Grabber.IsValid())
	{
		return true;
	}
	if (!bEnabled || !FSlateApplication::IsInitialized())
	{
		return false;
	}

	FrameLatencyVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("framegrabber.framelatency"));
	if (!FrameLatencyVariable)
	{
		UE_LOG(LogTemp, Error, TEXT("SnowfordDirector motion capture disabled: framegrabber.framelatency is unavailable"));
		return false;
	}

	PreviousFrameLatency = FrameLatencyVariable->GetInt();
	PreviousFrameLatencyPriority = static_cast<EConsoleVariableFlags>(
		FrameLatencyVariable->GetFlags() & ECVF_SetByMask);
	if (PreviousFrameLatency != 0)
	{
		// Use the existing priority for both the temporary override and the
		// restore. A lower SetByConstructor restore would be rejected after a
		// SetByCode override, leaving a global renderer setting changed.
		FrameLatencyVariable->Set(0, PreviousFrameLatencyPriority);
		if (FrameLatencyVariable->GetInt() != 0)
		{
			UE_LOG(LogTemp, Error,
				TEXT("SnowfordDirector motion capture disabled: cannot set framegrabber.framelatency=0 (current=%d flags=0x%x)"),
				FrameLatencyVariable->GetInt(), uint32(FrameLatencyVariable->GetFlags()));
			return false;
		}
		// ECVF_RenderThreadSafe variables keep a game-thread value and a render-thread
		// shadow value. FFrameGrabber snapshots the shadow value before its own
		// constructor flush, so it can otherwise cache the old latency and then see
		// the new value in its first render callback. That callback calls
		// FlushRenderingCommands from the render thread and crashes. Apply the CVar
		// propagation while we are still on the game thread, before constructing it.
		check(IsInGameThread());
		FlushRenderingCommands();
		bLatencyOverridden = true;
		UE_LOG(LogTemp, Warning,
			TEXT("SnowfordDirector motion capture temporarily set framegrabber.framelatency=0 (was %d) and synchronized the render-thread value to keep image and camera sample aligned"),
			PreviousFrameLatency);
	}
	else
	{
		// Also drain a possible startup CVar propagation before FFrameGrabber
		// snapshots the render-thread shadow value in its constructor.
		check(IsInGameThread());
		FlushRenderingCommands();
	}

	UWorld* CurrentWorld = World.Get();
	UGameViewportClient* ViewportClient = CurrentWorld ? CurrentWorld->GetGameViewport() : nullptr;
	TSharedPtr<SViewport> ViewportWidget = ViewportClient ? ViewportClient->GetGameViewportWidget() : nullptr;
	TSharedPtr<ISlateViewport> ViewportInterface = ViewportWidget.IsValid()
		? ViewportWidget->GetViewportInterface().Pin()
		: nullptr;
	if (!ViewportInterface.IsValid())
	{
		UE_LOG(LogTemp, Error, TEXT("SnowfordDirector motion capture cannot find the active game viewport"));
		RestoreFrameLatency();
		return false;
	}

	TSharedPtr<FSceneViewport> SceneViewport = StaticCastSharedPtr<FSceneViewport>(ViewportInterface);
	if (!SceneViewport.IsValid() || SceneViewport->GetSize().X <= 0 || SceneViewport->GetSize().Y <= 0)
	{
		UE_LOG(LogTemp, Error, TEXT("SnowfordDirector motion capture found an uninitialized game viewport"));
		RestoreFrameLatency();
		return false;
	}

	Grabber = MakeUnique<FFrameGrabber>(SceneViewport.ToSharedRef(), MotionCaptureSize, PF_B8G8R8A8, 3);
	Grabber->StartCapturingFrames();
	UE_LOG(LogTemp, Display, TEXT("SnowfordDirector motion_grabber viewport=%dx%d latency=%d"),
		SceneViewport->GetSize().X, SceneViewport->GetSize().Y,
		FrameLatencyVariable->GetInt());
	return true;
}

void FSnowfordMotionCapture::RestoreFrameLatency()
{
	if (bLatencyOverridden && FrameLatencyVariable)
	{
		FrameLatencyVariable->Set(PreviousFrameLatency, PreviousFrameLatencyPriority);
		if (FrameLatencyVariable->GetInt() != PreviousFrameLatency)
		{
			UE_LOG(LogTemp, Error,
				TEXT("SnowfordDirector motion failed to restore framegrabber.framelatency=%d (current=%d flags=0x%x)"),
				PreviousFrameLatency, FrameLatencyVariable->GetInt(), uint32(FrameLatencyVariable->GetFlags()));
		}
		else
		{
			// Keep the render-thread shadow in sync before another frame grabber can
			// be created later in this process.
			check(IsInGameThread());
			FlushRenderingCommands();
			UE_LOG(LogTemp, Display, TEXT("SnowfordDirector motion restored framegrabber.framelatency=%d"),
				PreviousFrameLatency);
		}
	}
	bLatencyOverridden = false;
	FrameLatencyVariable = nullptr;
}

uint64 FSnowfordMotionCapture::Request(uint64 EngineFrame, double BattleTime, int32 ShotSequence)
{
	if (!bEnabled || !RunState.IsValid() || bStopping || !IsInsideWindow(BattleTime))
	{
		return 0;
	}

	const uint64 Sample = ++RunState->NextSample;
	FRunState::FSample& Record = RunState->Samples.AddDefaulted_GetRef();
	Record.Sample = Sample;
	Record.EngineFrame = EngineFrame;
	Record.BattleTime = BattleTime;
	Record.ShotSequence = ShotSequence;
	Record.Filename = Folder / FString::Printf(TEXT("%08llu.jpg"), static_cast<unsigned long long>(Sample));
	RunState->SampleIndices.Add(Sample, RunState->Samples.Num() - 1);

	if (!EnsureGrabber())
	{
		Record.Status = TEXT("dropped");
		Record.Detail = TEXT("viewport_unavailable");
		++RunState->DroppedReadbacks;
		LogMotionDrop(Sample, EngineFrame, BattleTime, ShotSequence, TEXT("viewport_unavailable"));
		return Sample;
	}
	if (PendingReadbacks >= MaxPendingReadbacks)
	{
		Record.Status = TEXT("dropped");
		Record.Detail = TEXT("readback_backpressure");
		++RunState->DroppedReadbacks;
		LogMotionDrop(Sample, EngineFrame, BattleTime, ShotSequence, TEXT("readback_backpressure"));
		return Sample;
	}

	const FFramePayloadPtr Payload = MakeShared<FSnowfordMotionFramePayload, ESPMode::ThreadSafe>(
		Sample, EngineFrame, BattleTime, ShotSequence);
	Grabber->CaptureThisFrame(Payload);
	++PendingReadbacks;
	Record.Status = TEXT("queued");
	UE_LOG(LogTemp, Display,
		TEXT("SnowfordDirector motion_queued sample=%llu frame=%llu t=%.6f seq=%d"),
		static_cast<unsigned long long>(Sample), static_cast<unsigned long long>(EngineFrame),
		BattleTime, ShotSequence);
	return Sample;
}

void FSnowfordMotionCapture::Tick()
{
	if (!bEnabled || bStopping)
	{
		return;
	}
	PollWrites();
	DrainFrames();
	PollWrites();
}

void FSnowfordMotionCapture::DrainFrames()
{
	if (!Grabber.IsValid())
	{
		return;
	}

	TArray<FCapturedFrameData> Frames = Grabber->GetCapturedFrames();
	for (FCapturedFrameData& Frame : Frames)
	{
		PendingReadbacks = FMath::Max(0, PendingReadbacks - 1);
		const FSnowfordMotionFramePayload* Payload = Frame.GetPayload<FSnowfordMotionFramePayload>();
		if (!Payload || !RunState.IsValid())
		{
			UE_LOG(LogTemp, Warning, TEXT("SnowfordDirector motion_drop reason=missing_frame_payload"));
			continue;
		}

		const int32* RecordIndex = RunState->SampleIndices.Find(Payload->Sample);
		if (!RecordIndex || !RunState->Samples.IsValidIndex(*RecordIndex))
		{
			LogMotionDrop(Payload->Sample, Payload->EngineFrame, Payload->BattleTime,
				Payload->ShotSequence, TEXT("unknown_sample"));
			continue;
		}
		FRunState::FSample& Record = RunState->Samples[*RecordIndex];
		if (Record.Status != TEXT("queued"))
		{
			LogMotionDrop(Payload->Sample, Payload->EngineFrame, Payload->BattleTime,
				Payload->ShotSequence, TEXT("sample_already_closed"));
			continue;
		}
		if (Frame.BufferSize.X <= 0 || Frame.BufferSize.Y <= 0 ||
			Frame.ColorBuffer.Num() < Frame.BufferSize.X * Frame.BufferSize.Y)
		{
			Record.Status = TEXT("dropped");
			Record.Detail = TEXT("invalid_readback");
			++RunState->DroppedReadbacks;
			LogMotionDrop(Payload->Sample, Payload->EngineFrame, Payload->BattleTime,
				Payload->ShotSequence, TEXT("invalid_readback"));
			continue;
		}
		if (Record.EngineFrame != Payload->EngineFrame || Record.BattleTime != Payload->BattleTime ||
			Record.ShotSequence != Payload->ShotSequence)
		{
			Record.Status = TEXT("dropped");
			Record.Detail = TEXT("payload_metadata_mismatch");
			++RunState->DroppedReadbacks;
			LogMotionDrop(Payload->Sample, Payload->EngineFrame, Payload->BattleTime,
				Payload->ShotSequence, TEXT("payload_metadata_mismatch"));
			continue;
		}
		if (PendingWrites.Num() >= MaxPendingWrites)
		{
			Record.Status = TEXT("dropped");
			Record.Detail = TEXT("write_backpressure");
			++RunState->DroppedWrites;
			LogMotionDrop(Payload->Sample, Payload->EngineFrame, Payload->BattleTime,
				Payload->ShotSequence, TEXT("write_backpressure"));
			continue;
		}

		Record.Width = Frame.BufferSize.X;
		Record.Height = Frame.BufferSize.Y;
		TUniquePtr<FImageWriteTask> Task = MakeUnique<FImageWriteTask>();
		Task->PixelData = MakeUnique<TImagePixelData<FColor>>(
			Frame.BufferSize, TArray64<FColor>(MoveTemp(Frame.ColorBuffer)));
		Task->Filename = Record.Filename;
		Task->Format = EImageFormat::JPEG;
		Task->CompressionQuality = MotionJpegQuality;
		Task->bOverwriteFile = false;
		TFuture<bool> Future = WriteQueue->Enqueue(MoveTemp(Task), false);
		if (!Future.IsValid())
		{
			Record.Status = TEXT("dropped");
			Record.Detail = TEXT("image_write_queue_full");
			++RunState->DroppedWrites;
			LogMotionDrop(Payload->Sample, Payload->EngineFrame, Payload->BattleTime,
				Payload->ShotSequence, TEXT("image_write_queue_full"));
			continue;
		}

		Record.Status = TEXT("writing");
		FPendingWrite& Pending = PendingWrites.AddDefaulted_GetRef();
		Pending.Sample = Payload->Sample;
		Pending.Future = MoveTemp(Future);
	}
}

void FSnowfordMotionCapture::PollWrites()
{
	if (!RunState.IsValid())
	{
		return;
	}

	for (int32 Index = PendingWrites.Num() - 1; Index >= 0; --Index)
	{
		FPendingWrite& Pending = PendingWrites[Index];
		if (!Pending.Future.IsReady())
		{
			continue;
		}

		const bool bSuccess = Pending.Future.Get();
		const int32* RecordIndex = RunState->SampleIndices.Find(Pending.Sample);
		if (RecordIndex && RunState->Samples.IsValidIndex(*RecordIndex))
		{
			FRunState::FSample& Record = RunState->Samples[*RecordIndex];
			if (bSuccess)
			{
				Record.Status = TEXT("written");
				++RunState->Written;
				UE_LOG(LogTemp, Display,
					TEXT("SnowfordDirector motion_frame sample=%llu engineframe=%llu t=%.6f seq=%d w=%d h=%d file=%s"),
					static_cast<unsigned long long>(Record.Sample),
					static_cast<unsigned long long>(Record.EngineFrame), Record.BattleTime,
					Record.ShotSequence, Record.Width, Record.Height, *Record.Filename);
			}
			else
			{
				Record.Status = TEXT("failed");
				Record.Detail = TEXT("image_write_failed");
				++RunState->WriteFailures;
				LogMotionDrop(Record.Sample, Record.EngineFrame, Record.BattleTime,
					Record.ShotSequence, TEXT("image_write_failed"));
			}
		}
		PendingWrites.RemoveAtSwap(Index, 1, EAllowShrinking::No);
	}
}

void FSnowfordMotionCapture::StopCapturing(bool bFlushRenderCommands)
{
	if (Grabber.IsValid())
	{
		if (Grabber->IsCapturingFrames())
		{
			Grabber->StopCapturingFrames();
		}
		if (bFlushRenderCommands)
		{
			FlushRenderingCommands();
		}
		DrainFrames();
		Grabber.Reset();
	}

	if (RunState.IsValid())
	{
		for (FRunState::FSample& Record : RunState->Samples)
		{
			if (Record.Status == TEXT("queued"))
			{
				Record.Status = TEXT("missing_readback");
				Record.Detail = TEXT("no_presented_frame_before_shutdown");
				++RunState->MissingReadbacks;
				LogMotionDrop(Record.Sample, Record.EngineFrame, Record.BattleTime,
					Record.ShotSequence, TEXT("missing_readback_at_shutdown"));
			}
		}
	}
	PendingReadbacks = 0;

	RestoreFrameLatency();
}

void FSnowfordMotionCapture::Stop(bool bFlushRenderCommands)
{
	if (!bEnabled || bStopping)
	{
		return;
	}
	bStopping = true;
	StopCapturing(bFlushRenderCommands);
	PollWrites();

	if (bFlushRenderCommands && WriteQueue && !PendingWrites.IsEmpty())
	{
		TFuture<void> Fence = WriteQueue->CreateFence();
		if (Fence.WaitFor(FTimespan::FromSeconds(5.0)))
		{
			PollWrites();
		}
		else
		{
			UE_LOG(LogTemp, Warning,
				TEXT("SnowfordDirector motion write fence timed out with %d task(s) pending"), PendingWrites.Num());
		}
	}

	if (RunState.IsValid())
	{
		for (FPendingWrite& Pending : PendingWrites)
		{
			const int32* RecordIndex = RunState->SampleIndices.Find(Pending.Sample);
			if (RecordIndex && RunState->Samples.IsValidIndex(*RecordIndex) &&
				RunState->Samples[*RecordIndex].Status == TEXT("writing"))
			{
				RunState->Samples[*RecordIndex].Status = TEXT("pending_at_shutdown");
				RunState->Samples[*RecordIndex].Detail = TEXT("write_fence_timeout");
			}
		}
	}

	SealRun();
	bEnabled = false;
	WriteQueue = nullptr;
}

void FSnowfordMotionCapture::SealRun()
{
	if (bSealed || !RunState.IsValid())
	{
		return;
	}
	bSealed = true;
	FString Csv = TEXT("sample,engine_frame,battle_time,shot_sequence,width,height,file,status,detail\r\n");
	int32 Dropped = 0;
		for (const FRunState::FSample& Record : RunState->Samples)
	{
		if (Record.Status == TEXT("dropped") || Record.Status == TEXT("failed") ||
				Record.Status == TEXT("missing_readback") || Record.Status == TEXT("pending_at_shutdown"))
		{
			++Dropped;
		}
		Csv += FString::Printf(TEXT("%llu,%llu,%.6f,%d,%d,%d,%s,%s,%s\r\n"),
			static_cast<unsigned long long>(Record.Sample),
			static_cast<unsigned long long>(Record.EngineFrame), Record.BattleTime,
			Record.ShotSequence, Record.Width, Record.Height,
			*CsvField(FPaths::GetCleanFilename(Record.Filename)),
			*Record.Status, *CsvField(Record.Detail));
	}

	const FString Manifest = Folder / TEXT("manifest.csv");
	const bool bSaved = FFileHelper::SaveStringToFile(Csv, *Manifest,
		FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	UE_LOG(LogTemp, Display,
		TEXT("SnowfordDirector motion_summary folder=%s samples=%d written=%d dropped=%d dropped_readback=%d dropped_write=%d missing_readback=%d write_failed=%d manifest=%s manifest_ok=%d"),
		*Folder, RunState->Samples.Num(), RunState->Written, Dropped,
		RunState->DroppedReadbacks, RunState->DroppedWrites, RunState->MissingReadbacks,
		RunState->WriteFailures, *Manifest, int32(bSaved));
}

#endif // WITH_EDITOR
