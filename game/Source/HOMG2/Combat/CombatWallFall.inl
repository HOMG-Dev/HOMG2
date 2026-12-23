// During a whole-building failure, a separate primitive for every brick
// would be very expensive. Keep the face fragments in material batches and
// integrate their motion independently. Their final vertices remain in the
// batches after the last bounce. The standing stubs own tactical collision.
struct FWallChip
{
    int32 Begin,End;
    FVector Centre,Velocity,Axis;
    double Spin,Floor,Start;
    double Radius;
    bool Rest=false;
};

struct FWallBatch
{
    FProc Mesh;
    int Section=0;
    TArray<FWallChip> Chips;
    TArray<FVector> Points,Normals;
    TArray<FProcMeshTangent> Tangents;
    float Last=0;

    bool Update(float Now,double Gravity)
    {
        if(!Mesh.IsValid())return true;
        if(Now-Last<1.f/22.f)return false;
        auto* Surface=Mesh->GetProcMeshSection(Section);
        if(!Surface || Surface->ProcVertexBuffer.IsEmpty())return true;
        const int Count=Surface->ProcVertexBuffer.Num();
        if(!Points.Num())
        {
            Points.Reserve(Count);Normals.Reserve(Count);Tangents.Reserve(Count);
            for(const auto& V:Surface->ProcVertexBuffer)
            {
                Points.Add(V.Position);Normals.Add(V.Normal);Tangents.Add(V.Tangent);
            }
        }
        bool Moving=false,Dirty=false;
        for(auto& C:Chips)
        {
            if(C.Rest)continue;
            if(Now<C.Start){Moving=true;continue;}
            const FVector Old=C.Centre;
            double Time=FMath::Min(6.,Now-FMath::Max(double(Last),C.Start));
            double Angle=0.;
            while(Time>0. && !C.Rest)
            {
                const double Dt=FMath::Min(1./30.,Time);
                Time-=Dt;
                C.Centre+=C.Velocity*Dt+FVector(0,0,.5*Gravity*Dt*Dt);
                C.Velocity.Z+=Gravity*Dt;
                Angle+=C.Spin*Dt;
                if(C.Centre.Z<=C.Floor+C.Radius && C.Velocity.Z<=0.)
                {
                    C.Centre.Z=C.Floor+C.Radius;
                    C.Velocity*=.41;
                    C.Velocity.Z*=-.43;
                    C.Spin*=-.34;
                    C.Rest=C.Velocity.Z<32.;
                }
            }
            Moving|=!C.Rest;
            Dirty=true;
            const FQuat Q(C.Axis,Angle);
            for(int K=C.Begin;K<C.End;++K)
            {
                Points[K]=C.Centre+Q.RotateVector(Points[K]-Old);
                Normals[K]=Q.RotateVector(Normals[K]);
                Tangents[K].TangentX=Q.RotateVector(Tangents[K].TangentX);
            }
        }
        if(Dirty)Mesh->UpdateMeshSection(Section,Points,Normals,{}, {},Tangents);
        Last=Now;
        return !Moving;
    }
};

static void BatchWall(const FVertex& A,const FVertex& B,const FVertex& C,FSection& S,
    TArray<FWallChip>& Chips,FVector Source,FVector Base,double Born,FRandomStream& Random)
{
    // For vertical faces cut the actual triangle in its horizontal tangent
    // and elevation. Every resulting patch has a bounded footprint.
    const FVector Across=FVector::UpVector.Cross(A.Normal).GetSafeNormal();
    // In a structural failure a bonded pair of courses shares velocity.
    // Individual impacts always use the smaller single-brick cutter.
    const double H=FWallSite::Height*2.,W=FWallSite::Width;
    const double MinZ=FMath::Min3(A.Position.Z,B.Position.Z,C.Position.Z);
    const double MaxZ=FMath::Max3(A.Position.Z,B.Position.Z,C.Position.Z);
    const int Row0=FMath::FloorToInt((MinZ-Base.Z)/H),Row1=FMath::FloorToInt((MaxZ-Base.Z)/H);
    const double Zero=Base.Dot(Across);
    FBreachPolygon Work={A,B,C};
    for(int Y=Row0;Y<=Row1 && Work.Num()>=3;++Y)
    {
        FBreachPolygon Strip,Next;
        if(Y==Row1)Strip=MoveTemp(Work);
        else Split(Work,FVector::UpVector,Base.Z+H*(Y+1),Strip,Next);
        Work=MoveTemp(Next);
        if(Strip.Num()<3)continue;
        const double X0=Zero+((Y&1)?.5*W:0.);
        double Low=UE_BIG_NUMBER,High=-UE_BIG_NUMBER;
        for(const auto& V:Strip)
        {
            const double U=V.Position.Dot(Across);
            Low=FMath::Min(Low,U);High=FMath::Max(High,U);
        }
        const int Last=FMath::FloorToInt((High-X0)/W);
        for(int X=FMath::FloorToInt((Low-X0)/W);X<=Last && Strip.Num()>=3;++X)
        {
            FBreachPolygon Cell,Right;
            if(X==Last)Cell=MoveTemp(Strip);
            else Split(Strip,Across,X0+W*(X+1),Cell,Right);
            Strip=MoveTemp(Right);
            const int Begin=S.ProcVertexBuffer.Num();
            Emit(S,Cell);
            const int End=S.ProcVertexBuffer.Num();
            if(End==Begin)continue;
            const FVector P=A.Position+Across*(X0+W*(X+.5)-A.Position.Dot(Across))+
                FVector(0,0,Base.Z+H*(Y+.5)-A.Position.Z);
            const double Delay=.00012*FVector::Dist2D(P,Source)+.00015*FMath::Max(0.,P.Z-Base.Z);
            const double Power=Random.FRandRange(24.,119.);
            const FVector V=(P-Base).GetSafeNormal2D()*Power+Random.VRand()*47.;
            Chips.Add({Begin,End,P,V,Random.VRand(),Random.FRandRange(-6.,6.),
                Base.Z+Random.FRandRange(0.,15.),Born+Delay+Random.FRandRange(0.,.12),5.});
        }
    }
}
