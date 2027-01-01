#include "Snowford/SnowfordMotionCapture.h"

#if WITH_EDITOR

#include "Engine/GameViewportClient.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "ImageWriteQueue.h"
#include "ImageWriteTask.h"
#include "FrameGrabber.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "RenderingThread.h"
#include "RHIResources.h"
#include "Rendering/SlateRenderer.h"
#include "Slate/SceneViewport.h"
#include "Widgets/SWindow.h"
#include "Widgets/SViewport.h"

namespace
{
const FIntPoint MotionCaptureSize(640, 360);
constexpr int32 MotionJpegQuality = 90;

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

// UE 5.8 normalizes the destination rectangle by the capture rectangle,
// not the readback texture. A smaller reader would leave most pixels unwritten.
// Resolve at native size first, then resample the CPU image for the JPEG.
struct FSnowfordMotionCapture::FReadback final : FViewportSurfaceReader
{
	explicit FReadback(FIntPoint Size) : FViewportSurfaceReader(PF_B8G8R8A8, Size), NativeSize(Size) {}

	void Prepare(FIntPoint Size)
	{
		check(IsInRenderingThread());
		BlockUntilAvailable();
		if (NativeSize != Size)
		{
			Resize(Size.X, Size.Y);
			NativeSize = Size;
		}
		SetCaptureRect(FIntRect(FIntPoint::ZeroValue, Size));
		SetWindowSize(Size);
	}

	FIntPoint NativeSize;
};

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

	WriteQueue = &FModuleManager::Get().LoadModuleChecked<IImageWriteQueueModule>(TEXT("ImageWriteQueue")).GetWriteQueue();
	bEnabled = true;
	UE_LOG(LogTemp, Display,
		TEXT("SnowfordDirector motion_start folder=%s windows=%s size=%dx%d format=jpg quality=%d pending_readbacks=%d pending_writes=%d pipeline=async_one_frame"),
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

bool FSnowfordMotionCapture::EnsureCaptureHook()
{
	if (BackBufferReadyHandle.IsValid())
	{
		return true;
	}
	if (!bEnabled || !FSlateApplication::IsInitialized())
	{
		return false;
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
		return false;
	}

	TSharedPtr<FSceneViewport> SceneViewport = StaticCastSharedPtr<FSceneViewport>(ViewportInterface);
	if (!SceneViewport.IsValid() || SceneViewport->GetSize().X <= 0 || SceneViewport->GetSize().Y <= 0)
	{
		UE_LOG(LogTemp, Error, TEXT("SnowfordDirector motion capture found an uninitialized game viewport"));
		return false;
	}

	TSharedPtr<SWindow> Window = FSlateApplication::Get().FindWidgetWindow(ViewportWidget.ToSharedRef());
	if (!Window.IsValid())
	{
		UE_LOG(LogTemp, Error, TEXT("SnowfordDirector motion capture cannot find the game viewport window"));
		return false;
	}

	TargetWindowPtr = Window.Get();
	const FGeometry WidgetGeometry = ViewportWidget->GetCachedGeometry();
	const FGeometry WindowGeometry = Window->GetWindowGeometryInWindow();
	const TSharedPtr<FGenericWindow> NativeWindow = Window->GetNativeWindow();
	const float NativeDpi = NativeWindow.IsValid() ? NativeWindow->GetDPIScaleFactor() : 0.f;
	const FVector2D NativeSize = Window->GetSizeInScreen();
	UE_LOG(LogTemp, Display,
		TEXT("SnowfordDirector motion_geometry viewport_slate=%dx%d widget_abs=(%.1f,%.1f,%.1f,%.1f) window_abs=(%.1f,%.1f) native_size=(%.1f,%.1f) slate_scale=%.3f native_dpi=%.3f capture_rect_source=backbuffer_pixels"),
		SceneViewport->GetSize().X, SceneViewport->GetSize().Y,
		WidgetGeometry.GetAbsolutePosition().X, WidgetGeometry.GetAbsolutePosition().Y,
		WidgetGeometry.GetAbsoluteSize().X, WidgetGeometry.GetAbsoluteSize().Y,
		WindowGeometry.GetAbsoluteSize().X, WindowGeometry.GetAbsoluteSize().Y,
		NativeSize.X, NativeSize.Y, FSlateApplication::Get().GetApplicationScale(), NativeDpi);

	Surfaces.Reset();
	Surfaces.Reserve(3);
	SurfacePayloads.SetNum(3);
	SurfaceHasPayload.Init(0, 3);
	for (int32 Index = 0; Index < 3; ++Index)
	{
		Surfaces.Add(MakeUnique<FReadback>(SceneViewport->GetSize()));
	}
	DrainSurface = MakeUnique<FReadback>(SceneViewport->GetSize());
	check(IsInGameThread());
	FlushRenderingCommands();
	BackBufferReadyHandle = FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().AddRaw(
		this, &FSnowfordMotionCapture::OnBackBufferReadyToPresent);
	if (!BackBufferReadyHandle.IsValid())
	{
		DrainSurface.Reset();
		Surfaces.Reset();
		SurfacePayloads.Reset();
		SurfaceHasPayload.Reset();
		TargetWindowPtr = nullptr;
		UE_LOG(LogTemp, Error, TEXT("SnowfordDirector motion capture could not subscribe to BackBuffer presentation"));
		return false;
	}
	UE_LOG(LogTemp, Display, TEXT("SnowfordDirector motion_capture_hook viewport_slate=%dx%d ring=%d output=%dx%d"),
		SceneViewport->GetSize().X, SceneViewport->GetSize().Y, Surfaces.Num(),
		MotionCaptureSize.X, MotionCaptureSize.Y);
	return true;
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

	if (!EnsureCaptureHook())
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

	FFramePayload Payload;
	Payload.Sample = Sample;
	Payload.EngineFrame = EngineFrame;
	Payload.BattleTime = BattleTime;
	Payload.ShotSequence = ShotSequence;
	// Queue the sample *between* the preceding Slate present and this frame's draw.
	// Publishing directly from the game thread can tag the previous back buffer
	// with a new window's first sample when the render thread is one frame behind.
	ENQUEUE_RENDER_COMMAND(SnowfordRequestMotionFrame)(
		[this, Payload](FRHICommandListImmediate&)
		{
			if (RequestedFrame_RenderThread.IsSet())
			{
				// A skipped present must not shift the rest of a capture window.
				FReadyFrame Missed;
				Missed.Payload = RequestedFrame_RenderThread.GetValue();
				Missed.bMissedPresentation = true;
				ReadyFrames.Enqueue(MoveTemp(Missed));
			}
			RequestedFrame_RenderThread = Payload;
		});
	++PendingReadbacks;
	Record.Status = TEXT("queued");
	UE_LOG(LogTemp, Display,
		TEXT("SnowfordDirector motion_queued sample=%llu frame=%llu t=%.6f seq=%d"),
		static_cast<unsigned long long>(Sample), static_cast<unsigned long long>(EngineFrame),
		BattleTime, ShotSequence);
	return Sample;
}

void FSnowfordMotionCapture::OnBackBufferReadyToPresent(SWindow& SlateWindow,
	ISlateViewportProvider& ViewportProvider)
{
	if (&SlateWindow != TargetWindowPtr || Surfaces.IsEmpty())
	{
		return;
	}
	check(IsInRenderingThread());

	const FTextureRHIRef BackBuffer = ViewportProvider.GetBackBufferResource();
	if (!BackBuffer.IsValid())
	{
		return;
	}
	LastBackBuffer_RenderThread = BackBuffer;

	const bool bHasNewPayload = RequestedFrame_RenderThread.IsSet();
	if (!bHasNewPayload && PendingSurfaceIndex_RenderThread == INDEX_NONE)
	{
		return;
	}

	const int32 Width = BackBuffer->GetSizeX();
	const int32 Height = BackBuffer->GetSizeY();
	if (Width <= 0 || Height <= 0)
	{
		return;
	}

	const int32 ReadbackIndex = PendingSurfaceIndex_RenderThread;
	FViewportSurfaceReader* ReadbackSurface = ReadbackIndex != INDEX_NONE
		? Surfaces[ReadbackIndex].Get()
		: nullptr;
	int32 WriteIndex = INDEX_NONE;
	FReadback* WriteSurface = nullptr;
	if (bHasNewPayload)
	{
		WriteIndex = NextSurfaceIndex_RenderThread;
		if (WriteIndex == ReadbackIndex)
		{
			WriteIndex = (WriteIndex + 1) % Surfaces.Num();
		}
		WriteSurface = Surfaces[WriteIndex].Get();
		WriteSurface->Prepare(FIntPoint(Width, Height));
		WriteSurface->Initialize();
		SurfacePayloads[WriteIndex] = RequestedFrame_RenderThread.GetValue();
		RequestedFrame_RenderThread.Reset();
		SurfaceHasPayload[WriteIndex] = 1;
		PendingSurfaceIndex_RenderThread = WriteIndex;
		NextSurfaceIndex_RenderThread = (WriteIndex + 1) % Surfaces.Num();
	}
	else
	{
		// A separate scratch surface lets the final sampled frame be read back
		// without creating another frame that would itself need draining.
		WriteSurface = DrainSurface.Get();
		if (!WriteSurface)
		{
			return;
		}
		WriteSurface->Prepare(FIntPoint(Width, Height));
		PendingSurfaceIndex_RenderThread = INDEX_NONE;
	}

	if (!bCaptureGeometryLogged)
	{
		bCaptureGeometryLogged = true;
		UE_LOG(LogTemp, Display,
			TEXT("SnowfordDirector motion_backbuffer size=%dx%d capture_rect=(0,0,%d,%d) output=%dx%d source=actual_backbuffer_pixels resample=cpu_native"),
			Width, Height, Width, Height, MotionCaptureSize.X, MotionCaptureSize.Y);
	}

	const int32 CompletedSurfaceIndex = ReadbackIndex;
	WriteSurface->ResolveRenderTarget(ReadbackSurface, BackBuffer,
		[this, CompletedSurfaceIndex](FColor* ColorBuffer, int32 BufferWidth, int32 BufferHeight)
		{
			if (CompletedSurfaceIndex != INDEX_NONE)
			{
				OnFrameReady(CompletedSurfaceIndex, ColorBuffer, BufferWidth, BufferHeight);
			}
		});

}

void FSnowfordMotionCapture::OnFrameReady(int32 SurfaceIndex, FColor* ColorBuffer, int32 Width, int32 Height)
{
	check(IsInRenderingThread());
	if (!Surfaces.IsValidIndex(SurfaceIndex))
	{
		return;
	}
	if (!SurfaceHasPayload.IsValidIndex(SurfaceIndex) || SurfaceHasPayload[SurfaceIndex] == 0)
	{
		UE_LOG(LogTemp, Error, TEXT("SnowfordDirector motion_readback_missing_payload surface=%d"), SurfaceIndex);
		return;
	}

	FReadyFrame Frame;
	Frame.Payload = SurfacePayloads[SurfaceIndex];
	SurfaceHasPayload[SurfaceIndex] = 0;
	// MapStagingSurface can return a padded row pitch, in pixels.
	Frame.Size = Surfaces[SurfaceIndex]->NativeSize;
	Frame.bValid = ColorBuffer && Width >= Frame.Size.X && Height >= Frame.Size.Y;
	if (Frame.bValid)
	{
		Frame.Pixels.SetNumUninitialized(int64(Frame.Size.X) * Frame.Size.Y);
		for (int32 Y = 0; Y < Frame.Size.Y; ++Y)
		{
			FMemory::Memcpy(Frame.Pixels.GetData() + int64(Y) * Frame.Size.X,
				ColorBuffer + int64(Y) * Width, Frame.Size.X * sizeof(FColor));
		}
	}
	ReadyFrames.Enqueue(MoveTemp(Frame));
}

void FSnowfordMotionCapture::DrainPendingReadback_RenderThread()
{
	check(IsInRenderingThread());
	if (PendingSurfaceIndex_RenderThread == INDEX_NONE)
	{
		LastBackBuffer_RenderThread.SafeRelease();
		return;
	}

	const int32 ReadbackIndex = PendingSurfaceIndex_RenderThread;
	PendingSurfaceIndex_RenderThread = INDEX_NONE;
	if (LastBackBuffer_RenderThread.IsValid() && DrainSurface.IsValid() && Surfaces.IsValidIndex(ReadbackIndex))
	{
		DrainSurface->Prepare(FIntPoint(LastBackBuffer_RenderThread->GetSizeX(), LastBackBuffer_RenderThread->GetSizeY()));
		DrainSurface->ResolveRenderTarget(Surfaces[ReadbackIndex].Get(), LastBackBuffer_RenderThread,
			[this, ReadbackIndex](FColor* ColorBuffer, int32 Width, int32 Height)
			{
				OnFrameReady(ReadbackIndex, ColorBuffer, Width, Height);
			});
	}
	else if (Surfaces.IsValidIndex(ReadbackIndex))
	{
		// Reset is safe here because StopCapturing flushes the render command
		// queue before destroying the readers.
		Surfaces[ReadbackIndex]->Reset();
		if (SurfaceHasPayload.IsValidIndex(ReadbackIndex))
		{
			SurfaceHasPayload[ReadbackIndex] = 0;
		}
	}
	LastBackBuffer_RenderThread.SafeRelease();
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
	FReadyFrame Frame;
	while (ReadyFrames.Dequeue(Frame))
	{
		PendingReadbacks = FMath::Max(0, PendingReadbacks - 1);
		if (!RunState.IsValid())
		{
			UE_LOG(LogTemp, Warning, TEXT("SnowfordDirector motion_drop reason=missing_frame_payload"));
			continue;
		}

		const int32* RecordIndex = RunState->SampleIndices.Find(Frame.Payload.Sample);
		if (!RecordIndex || !RunState->Samples.IsValidIndex(*RecordIndex))
		{
			LogMotionDrop(Frame.Payload.Sample, Frame.Payload.EngineFrame, Frame.Payload.BattleTime,
				Frame.Payload.ShotSequence, TEXT("unknown_sample"));
			continue;
		}
		FRunState::FSample& Record = RunState->Samples[*RecordIndex];
		if (Record.Status != TEXT("queued"))
		{
			LogMotionDrop(Frame.Payload.Sample, Frame.Payload.EngineFrame, Frame.Payload.BattleTime,
				Frame.Payload.ShotSequence, TEXT("sample_already_closed"));
			continue;
		}
		if (Frame.bMissedPresentation)
		{
			Record.Status = TEXT("missing_readback");
			Record.Detail = TEXT("no_presented_frame_before_next_request");
			++RunState->MissingReadbacks;
			LogMotionDrop(Record.Sample, Record.EngineFrame, Record.BattleTime, Record.ShotSequence, *Record.Detail);
			continue;
		}
		if (!Frame.bValid || Frame.Size.X <= 0 || Frame.Size.Y <= 0 ||
			Frame.Pixels.Num() < int64(Frame.Size.X) * int64(Frame.Size.Y))
		{
			Record.Status = TEXT("dropped");
			Record.Detail = TEXT("invalid_readback");
			++RunState->DroppedReadbacks;
			LogMotionDrop(Frame.Payload.Sample, Frame.Payload.EngineFrame, Frame.Payload.BattleTime,
				Frame.Payload.ShotSequence, TEXT("invalid_readback"));
			continue;
		}
		if (Record.EngineFrame != Frame.Payload.EngineFrame || Record.BattleTime != Frame.Payload.BattleTime ||
			Record.ShotSequence != Frame.Payload.ShotSequence)
		{
			Record.Status = TEXT("dropped");
			Record.Detail = TEXT("payload_metadata_mismatch");
			++RunState->DroppedReadbacks;
			LogMotionDrop(Frame.Payload.Sample, Frame.Payload.EngineFrame, Frame.Payload.BattleTime,
				Frame.Payload.ShotSequence, TEXT("payload_metadata_mismatch"));
			continue;
		}
		if (PendingWrites.Num() >= MaxPendingWrites)
		{
			Record.Status = TEXT("dropped");
			Record.Detail = TEXT("write_backpressure");
			++RunState->DroppedWrites;
			LogMotionDrop(Frame.Payload.Sample, Frame.Payload.EngineFrame, Frame.Payload.BattleTime,
				Frame.Payload.ShotSequence, TEXT("write_backpressure"));
			continue;
		}

		if (Frame.Size != MotionCaptureSize)
		{
			TArray64<FColor> Scaled;
			Scaled.SetNumUninitialized(MotionCaptureSize.X * MotionCaptureSize.Y);
			FImageUtils::ImageResize(Frame.Size.X, Frame.Size.Y,
				TArrayView<const FColor>(Frame.Pixels.GetData(), int32(Frame.Pixels.Num())),
				MotionCaptureSize.X, MotionCaptureSize.Y,
				TArrayView<FColor>(Scaled.GetData(), int32(Scaled.Num())), true);
			Frame.Pixels = MoveTemp(Scaled);
			Frame.Size = MotionCaptureSize;
		}
		Record.Width = Frame.Size.X;
		Record.Height = Frame.Size.Y;
		TUniquePtr<FImageWriteTask> Task = MakeUnique<FImageWriteTask>();
		Task->PixelData = MakeUnique<TImagePixelData<FColor>>(
			Frame.Size, MoveTemp(Frame.Pixels));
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
			LogMotionDrop(Frame.Payload.Sample, Frame.Payload.EngineFrame, Frame.Payload.BattleTime,
				Frame.Payload.ShotSequence, TEXT("image_write_queue_full"));
			continue;
		}

		Record.Status = TEXT("writing");
		FPendingWrite& Pending = PendingWrites.AddDefaulted_GetRef();
		Pending.Sample = Frame.Payload.Sample;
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
	check(IsInGameThread());
	// Finish all submitted draws with the callback still bound. The game
	// thread has stopped submitting requests and owns delegate removal.
	if (BackBufferReadyHandle.IsValid())
	{
		FlushRenderingCommands();
	}
	if (BackBufferReadyHandle.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().Remove(BackBufferReadyHandle);
	}
	BackBufferReadyHandle.Reset();

	if (!Surfaces.IsEmpty())
	{
		ENQUEUE_RENDER_COMMAND(SnowfordMotionCaptureDrain)(
			[this](FRHICommandListImmediate& RHICmdList)
			{
				RequestedFrame_RenderThread.Reset();
				DrainPendingReadback_RenderThread();
			});
		// This command runs after any in-flight back-buffer callback. Draining and
		// fencing here keeps every reader and callback target alive until the
		// render-thread-only surface index and back-buffer reference are retired.
		FlushRenderingCommands();
	}
	DrainFrames();

	// Any unpresented request remains queued in the manifest.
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
	DrainSurface.Reset();
	Surfaces.Reset();
	SurfacePayloads.Reset();
	SurfaceHasPayload.Reset();
	TargetWindowPtr = nullptr;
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
