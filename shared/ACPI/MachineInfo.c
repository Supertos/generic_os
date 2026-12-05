/* Supertos Industries (2012 - 2026) */
#include "MachineInfo.h"
#include "Methods.h"
#include "Tables.h"


#define DUMMY_DOMAIN(cpus) (DomainInfo){ .CoreCount = cpus, .Flags = VALID, .Range = (Memory){ 0, ~0ULL }, .AvgLatency = SLIT_SELF }

#define SRATActive(self) (self->Flags & SRAT_ACTIVE)
#define CPUDomain(self)  (self->LowDomain | (self->HighDomain[0] << 8) | (self->HighDomain[1] << 16) | (self->HighDomain[2] << 24))


bool CoreByID( void* self, void* id ) {
	CPUAffinity* aff = (CPUAffinity*)self;
	return SRATActive(aff) && (aff->ID == *(CoreID*)id);
}


bool DomainByID( void* self, void* id ) {
	MemoryAffinity* aff = (MemoryAffinity*)self;
	return SRATActive(aff) && (aff->ID == *(DomainID*)id);
}


bool DomainCore( void* self, void* id ) {
	CPUAffinity* aff = (CPUAffinity*)self;
	return SRATActive(aff) && CPUDomain(aff) == *(DomainID*)id;
}


static inline u8* Latency( MachineInfo* self, usize id ) {
	SLIT* slit = self->SLIT;
	return &slit->Latency[slit->LocalityCount * id];
}

static inline u8 AvgLatency( MachineInfo* self, usize id ) {
	if( self->SLIT == NULL ) return SLIT_SELF;
	u64 latency = 0;
	for( DomainID j = 0; j < DomainCount(self); j++ )
		latency += Latency(self, id)[j];
	
	return latency / DomainCount(self);
}


DomainID MedianDomain( MachineInfo* self ) {
	if( self->SLIT == NULL ) return 0;
	u64 	 minLatency = ~0ULL;
	DomainID bestDomain = (DomainID)~0ULL;

	for( DomainID i = 0; i < DomainCount(self); i++ ) {
		u64 avgLatency = AvgLatency(self, i);

		if( avgLatency >= minLatency ) continue;
		minLatency = avgLatency;
		bestDomain = i;
	}

	return bestDomain;
}


DomainID DomainCount( MachineInfo* self ) {
	SLIT* slit = self->SLIT;
	ACPIHeader* srat = self->SRAT;
	
	if( srat == NULL ) return 1;
	if( slit != NULL ) return slit->LocalityCount;

	// Multiple entries may correspond to single ProximityDomain.
	if( self->Domains == 0 ) {
		MemoryAffinity* cur = NULL;
		do {
			cur = NextACPIEntry( srat, sizeof(SRAT), cur, SRAT_MEM, NULL, NULL );
			if( cur == NULL || !SRATActive(cur) ) continue;
			self->Domains = max(self->Domains, cur->ID + 1); // ACPI Spec; SLIT definition implies ProximityDomain numeration is dense.
		} while( cur != NULL );
	}

	return self->Domains;
}


CoreID CoreCount( MachineInfo* self ) {
	SRAT* srat = self->SRAT;
	if( srat == NULL ) return 1;

	if( self->Cores == 0 )
		self->Cores = ACPIEntryCount( self->SRAT, sizeof(SRAT), SRAT_CPU, NULL, NULL );
	
	return self->Cores;
}


void LatencyOfDomain( MachineInfo* self, DomainInfo info, u8 out[] ) {
	for( usize i = 0; i < DomainCount(self); i++ )
		if( self->SLIT != NULL )
			out[i] = Latency(self, info.ID)[i];
		else
			out[i] = (info.ID == i) ? SLIT_SELF : SLIT_SELF * 2;
}


static inline DomainInfo CollectDomainInfo( MachineInfo* self, u32 id ) {
	if( id >= DomainCount(self) ) return (DomainInfo){0};
	if( self->SRAT == NULL ) return DUMMY_DOMAIN( CoreCount(self) );

	ACPIHeader* srat 	  = self->SRAT;
	Memory 			block = {~0ULL, 0};
	MemoryAffinity* cur   = NULL;
	
	do {
		cur = NextACPIEntry( srat, sizeof(SRAT), cur, SRAT_MEM, DomainByID, &id );
		if( cur == NULL ) break;
		block = MemoryConverge( block, MemoryNew(cur->Base, cur->Size) );
	} while( true );

	return (DomainInfo){
		.AvgLatency = AvgLatency(self, id),
		.CoreCount = ACPIEntryCount( srat, sizeof(SRAT), SRAT_CPU, DomainCore, &id ),
		.Flags = VALID,
		.ID = id,
		.Range = block
	};
}


DomainInfo NextDomainInfo( MachineInfo* self ) {
	return CollectDomainInfo(self, self->CurDomain++);
}


CoreInfo NextCoreInfo( MachineInfo* self ) {
	if( self->CurCore >= CoreCount(self) ) return (CoreInfo){0};
	SRAT* srat = self->SRAT;
	
	if( srat == NULL ) {
		self->CurCore++;
		return (CoreInfo){ .ID = 0, .Domain = 0, .Flags = VALID };
	}

	CPUAffinity* cur = NextACPIEntry( self->SRAT, sizeof(SRAT), NULL, SRAT_CPU, CoreByID, &self->CurCore );
	self->CurCore++;
	return (CoreInfo){
		.Domain = CPUDomain(cur),
		.Flags = VALID,
		.ID = cur->ID
	};
}

MachineInfo MachineInfoNew( RootTable* root ) {
	return (MachineInfo){
		.SLIT = FindACPITable( root->XSDT, SLIT_SIGN ),
		.SRAT = FindACPITable( root->XSDT, SRAT_SIGN )
	};
}


bool ReachableLatency( u8 latency ) {
	return latency != SLIT_UNREACHABLE;
}