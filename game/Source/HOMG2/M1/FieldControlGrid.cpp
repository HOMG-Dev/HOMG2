#include "M1/FieldMatchSession.h"

int32 FFieldControlGrid::Cell(const FVector& Location)
{
    if (Location.ContainsNaN() || FMath::Abs(Location.X) > 5000 || FMath::Abs(Location.Y) > 3000) return INDEX_NONE;
    const int32 X = FMath::Min(Columns - 1, FMath::FloorToInt((Location.X + 5000) / CellSize));
    const int32 Y = FMath::Min(Rows - 1, FMath::FloorToInt((Location.Y + 3000) / CellSize));
    return Y * Columns + X;
}

void FFieldControlGrid::Sample(TConstArrayView<FVector> Allies, TConstArrayView<FVector> Rivals)
{
    auto Update = [this](TConstArrayView<FVector> Positions, bool bEast)
    {
        bool Occupied[Rows * Columns]{};
        for (const FVector& Position : Positions)
        {
            const int32 I = Cell(Position);
            if (I != INDEX_NONE) Occupied[I] = true;
        }
        for (int32 I = 0; I < Rows * Columns; ++I)
        {
            int32& Score = bEast ? Scores[I].Y : Scores[I].X;
            Score = FMath::Clamp(Score + (Occupied[I] ? 3 : -1), 0, Maximum);
        }
    };
    Update(Allies, false);
    Update(Rivals, true);
}

bool FFieldControlGrid::Owns(int32 Index, bool bEast) const
{
    if (Index < 0 || Index >= Rows * Columns) return false;
    const FIntPoint Score = Scores[Index];
    return bEast ? Score.Y > Threshold && Score.X <= Threshold : Score.X > Threshold && Score.Y <= Threshold;
}

TArray<FVector> FFieldControlGrid::ProjectEdges(bool bEast) const
{
    TArray<FVector> Points;
    int32 Previous = INDEX_NONE;
    for (int32 Row = 0; Row < Rows; ++Row)
    {
        int32 Edge = INDEX_NONE;
        for (int32 Column = 0; Column < Columns; ++Column)
        {
            const int32 X = bEast ? Column : Columns - 1 - Column;
            if (Owns(Row * Columns + X, bEast))
            {
                Edge = X + (bEast ? 0 : 1);
                break;
            }
        }
        if (Edge != INDEX_NONE)
        {
            const double X = Edge * CellSize - 5000;
            const double Y = Row * CellSize - 3000;
            // Join only adjacent edges of touching cells. Isolated rows keep their own segment.
            if (Previous != INDEX_NONE && FMath::Abs(Previous - Edge) <= 1)
            {
                Points.Last().X = (Points.Last().X + X) * 0.5;
                const FVector Join = Points.Last();
                Points.Add(Join);
            }
            else Points.Emplace(X, Y, 35);
            Points.Emplace(X, Y + CellSize, 35);
        }
        Previous = Edge;
    }
    return Points;
}

void UFieldMatchSession::SampleControl(TConstArrayView<FVector> Allies, TConstArrayView<FVector> Rivals)
{
    if (State.Phase == EFieldMatchPhase::Settlement) return;
    Control.Sample(Allies, Rivals);
    if (State.bSampleMap) return;
    TArray<FVector> Edges;
    if (State.bDetailsAuthorized) Edges = Control.ProjectEdges(false);
    bool bDirty = Edges != State.OwnFrontEdges;
    State.OwnFrontEdges = MoveTemp(Edges);
    for (auto* Orders : { &State.CommittedBattalionOrders, &State.DraftBattalionOrders })
    {
        for (FFieldBattalionOrderSnapshot& Order : *Orders)
        {
            const bool bEast = State.Battalions.IsValidIndex(1) && Order.BattalionId == State.Battalions[1].Id;
            const auto NewType = Control.Owns(Control.Cell(Order.TargetLocation), bEast)
                ? EFieldBattalionOrderType::Defend : EFieldBattalionOrderType::Attack;
            bDirty |= Order.Type != NewType;
            Order.Type = NewType;
        }
    }
    if (bDirty) Changed.Broadcast();
}
