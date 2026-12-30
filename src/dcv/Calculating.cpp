#include "Calculating.h"
#include <algorithm>
#include <cmath>
#include <iostream>

#include "Snapshot.h"

//tolerance for comparing accumulated times [s]
#define TIME_TOLERANCE 1e-3

void Calculating::initialize(int* endType, GeometricProperties* geometricProperties, ProcessProperties* processProperties, MaterialProperties* materialProperties, std::shared_ptr<std::vector<std::shared_ptr<Snapshot>>> snapshots) {
	this->endType = endType;
	this->geometricProperties = geometricProperties;
	this->processProperties = processProperties;
	this->materialProperties = materialProperties;

	this->snapshots = snapshots;

	//std::cout << "Calculating constructed!" << std::endl;
}

void Calculating::update() {
	this->destroy();

	int radiusPointNr = geometricProperties->getRadiusPointNr();
	int axisPointNr = geometricProperties->getAxisPointNr();

	previousRadiusNr = radiusPointNr;

	previousHeatMap = new float* [radiusPointNr];
	currentHeatMap = new float* [radiusPointNr];

	for (int i = 0; i < radiusPointNr; i++) {
		previousHeatMap[i] = new float[axisPointNr];
		currentHeatMap[i] = new float[axisPointNr];

		for (int j = 0; j < axisPointNr; j++) {
			previousHeatMap[i][j] = *processProperties->getInitialTemperaturePointer();
		}
	}

	auto initSnapshot = std::make_shared<Snapshot>(previousHeatMap, *processProperties->getInitialTemperaturePointer(), *processProperties->getInitialTemperaturePointer(), *processProperties->getEnvironmentTemperaturePointer(), 0, geometricProperties, *processProperties->getColorIndexPointer());
	initSnapshot->generateBuffers();
	snapshots->push_back(initSnapshot);

	//std::cout << "Calculating updated!" << std::endl;
}

bool Calculating::checkFinished() {
	std::future_status status;

	status = finishedFuture.wait_for(std::chrono::milliseconds(0));

	if (status == std::future_status::ready) {
		return finishedFuture.get();
	}

	return false;
}


Calculating::~Calculating() {
	destroy();
}

void Calculating::destroy() {
	if (previousHeatMap != nullptr && currentHeatMap != nullptr) {
		for (int i = 0; i < previousRadiusNr; i++) {
			delete[] previousHeatMap[i];
			delete[] currentHeatMap[i];
		}

		delete[] previousHeatMap;
		delete[] currentHeatMap;

		previousHeatMap = nullptr;
		currentHeatMap = nullptr;
	}

	//std::cout << "Calculating destroyed!" << std::endl;
}

void Calculating::calculate() {
	finishedFuture = finished.get_future();

	// std::cout << "Material properties: " << std::endl;	
	// std::cout << "\tHeat capacity: " << *materialProperties->getHeatcapacityPointer() << std::endl;
	// std::cout << "\tDensity: " << *materialProperties->getDensityPointer()<< std::endl;
	// std::cout << "\tHeat transfer " << *materialProperties->getHeatTransferCoefficientPointer() << std::endl;
	// std::cout << "\tHeat Conductivity: " << *materialProperties->getHeatConductivityPointer() << std::endl;

	// std::cout << "Process properties: " << std::endl;
	// std::cout << "\tEnd Type: " << endType << std::endl;
	// std::cout << "\tTimeStep: " << *processProperties->getTimeStepPointer()<< std::endl;
	// std::cout << "\tSnapshot delta-time: " << *processProperties->getSnapshotIntervalPointer() << std::endl;

	// std::cout << "\tInitial Temperature: " << *processProperties->getInitialTemperaturePointer() << std::endl;
	// std::cout << "\tEnvironment Temperature: " << *processProperties->getEnvironmentTemperaturePointer() << std::endl;

	runProcess.store(true);

	if (*endType == 0) {
		//std::cout << "\tTarget temperature: " << *processProperties->getTargetTemperaturePointer() << std::endl;
		thread = std::thread {&Calculating::calculateTargetTemperature, this};
	}
	else {
		//std::cout << "\tTime span: " << *processProperties->getTargetTimeSpanPointer() << std::endl;
		thread = std::thread{&Calculating::calculateTimeSpan, this};
	}
}

void Calculating::calculateTargetTemperature() {
	unsigned int currentTickNumber = 1;

	double timeStep = *processProperties->getTimeStepPointer();
	int snapshotDeltaTime = *processProperties->getSnapshotIntervalPointer();
	float targetTemperature = *processProperties->getTargetTemperaturePointer();

	double lastSnapshotTime = 0;

	while (runProcess.load()) {
		double currentTime = currentTickNumber++ * timeStep;
		unsigned int ellapsedSecs = round(currentTime);

		calculateTimeStep(timeStep);

		if (currentTime - lastSnapshotTime >= snapshotDeltaTime - TIME_TOLERANCE) {
			float averageTemp = getAverageTemperature(previousHeatMap);
			//std::cout << "averageTemp: " << averageTemp << ", target: " << targetTemperature << std::endl;

			snapshots->push_back(std::make_shared<Snapshot>(previousHeatMap, averageTemp, *processProperties->getInitialTemperaturePointer(), *processProperties->getEnvironmentTemperaturePointer(), ellapsedSecs, geometricProperties, *processProperties->getColorIndexPointer()));

			if (averageTemp < targetTemperature) {
				processProperties->setResultTimeSpan(ellapsedSecs);
				break;
			}

			lastSnapshotTime = currentTime;
		}
	}

	//std::cout << "snapshot count: " << snapshots->size();

	finished.set_value(true);
}

void Calculating::calculateTimeSpan() {
	//std::cout << "Calculating time span!" << std::endl;

	double timeStep = *processProperties->getTimeStepPointer();
	double targetTimeSpan = *processProperties->getTargetTimeSpanPointer() * 60.0;
	int snapshotDeltaTime = *processProperties->getSnapshotIntervalPointer();

	//the last step is shortened if the time span is not a multiple of the time step
	int timeticks = (int) std::ceil((targetTimeSpan - TIME_TOLERANCE) / timeStep);

	double previousTime = 0;
	double lastSnapshotTime = 0;

	//std::cout << "Time ticks: " << timeticks << std::endl;
	
	for (int t = 1; t <= timeticks && runProcess.load(); t++) {
		bool isLastStep = t == timeticks;
		double currentTime = isLastStep ? targetTimeSpan : t * timeStep;

		unsigned int ellapsedSecs = round(currentTime);

		calculateTimeStep(currentTime - previousTime);
		previousTime = currentTime;

		//the final state is always stored
		if (isLastStep || currentTime - lastSnapshotTime >= snapshotDeltaTime - TIME_TOLERANCE) {
			//std::cout << "currentTime: " << currentTime << ", ellapsedSecs: " << ellapsedSecs << std::endl;
			float averageTemp = getAverageTemperature(previousHeatMap);

			snapshots->push_back(std::make_shared<Snapshot>(previousHeatMap, averageTemp, *processProperties->getInitialTemperaturePointer(), *processProperties->getEnvironmentTemperaturePointer(), ellapsedSecs, geometricProperties, *processProperties->getColorIndexPointer()));

			if (isLastStep) {
				processProperties->setResultTemperature(averageTemp);
				break;
			}

			lastSnapshotTime = currentTime;
		}
	}

	//std::cout << "Snapshot count: " << snapshots->size();

	finished.set_value(true);
}

void Calculating::stop() {
	if (runProcess.load()) {
		runProcess.store(false);
		thread.join();
	}
}

//Explicit finite volume step: every node owns a ring shaped cell whose faces are halfway between the neighbouring nodes.
//The heat leaving a cell always enters its neighbour, so energy is only exchanged with the environment at the surface.
void Calculating::calculateTimeStep(double timeStep) {
	const double transferConstant = materialProperties->getTransferConstant();
	const double conductionConstant = materialProperties->getConductionConstant();
	const double environmentTemperature = *processProperties->getEnvironmentTemperaturePointer();

	const float* radiusPoints = geometricProperties->getRadiusPointsPointer();
	const float* radiusSectionLengths = geometricProperties->getRadiusSectionsPointer();
	const float* axisSectionLengths = geometricProperties->getAxisSectionsPointer();

	const int axisPointNr = geometricProperties->getAxisPointNr();
	const int radiusPointNr = geometricProperties->getRadiusPointNr();

	//the temperature field is symmetrical to the middle of the axis, only the bottom half has to be calculated
	const int calculatedAxisPointNr = (axisPointNr + 1) / 2;

	//rates [1/s] at which a cell approaches the temperature of its neighbours (or that of the environment at the surface)
	std::vector<double> innerRates(radiusPointNr), outerRates(radiusPointNr);
	std::vector<double> lowerRates(calculatedAxisPointNr), upperRates(calculatedAxisPointNr);

	double maxRadialRate = 0;
	for (int i = 0; i < radiusPointNr; i++) {
		const bool isCenter = i == 0;
		const bool isSide = i == radiusPointNr - 1;

		const double innerRadius = isCenter ? 0.0 : (radiusPoints[i - 1] + radiusPoints[i]) / 2.0;
		const double outerRadius = isSide ? radiusPoints[i] : (radiusPoints[i] + radiusPoints[i + 1]) / 2.0;
		//cell volume and face areas are both divided by (2 * PI * cell height)
		const double area = (outerRadius * outerRadius - innerRadius * innerRadius) / 2.0;

		innerRates[i] = isCenter ? 0.0 : conductionConstant * innerRadius / (radiusSectionLengths[i - 1] * area);
		outerRates[i] = isSide ? transferConstant * outerRadius / area : conductionConstant * outerRadius / (radiusSectionLengths[i] * area);

		maxRadialRate = std::max(maxRadialRate, innerRates[i] + outerRates[i]);
	}

	double maxAxialRate = 0;
	for (int j = 0; j < calculatedAxisPointNr; j++) {
		const bool isBottom = j == 0;
		const double height = isBottom ? axisSectionLengths[0] / 2.0 : (axisSectionLengths[j - 1] + axisSectionLengths[j]) / 2.0;

		lowerRates[j] = isBottom ? transferConstant / height : conductionConstant / (axisSectionLengths[j - 1] * height);
		upperRates[j] = conductionConstant / (axisSectionLengths[j] * height);

		maxAxialRate = std::max(maxAxialRate, lowerRates[j] + upperRates[j]);
	}

	//the explicit scheme is only stable if (time step * rate) <= 1, so longer time steps are divided into smaller ones
	const double requiredSubSteps = std::ceil(timeStep * (maxRadialRate + maxAxialRate));
	const int subStepNr = std::isfinite(requiredSubSteps) ? (int) std::clamp(requiredSubSteps, 1.0, 1e9) : 1;
	const double subTimeStep = timeStep / subStepNr;

	for (int step = 0; step < subStepNr && runProcess.load(); step++) {
		for (int i = 0; i < radiusPointNr; i++) {
			const float* current = previousHeatMap[i];
			const float* inner = i == 0 ? nullptr : previousHeatMap[i - 1];
			const float* outer = i == radiusPointNr - 1 ? nullptr : previousHeatMap[i + 1];

			for (int j = 0; j < calculatedAxisPointNr; j++) {
				const double temperature = current[j];

				const double innerTemperature = inner != nullptr ? inner[j] : temperature;
				const double outerTemperature = outer != nullptr ? outer[j] : environmentTemperature;
				const double lowerTemperature = j == 0 ? environmentTemperature : current[j - 1];
				const double upperTemperature = current[j + 1];

				const double temperatureRate = innerRates[i] * (innerTemperature - temperature)
					+ outerRates[i] * (outerTemperature - temperature)
					+ lowerRates[j] * (lowerTemperature - temperature)
					+ upperRates[j] * (upperTemperature - temperature);

				const float newTemperature = (float) (temperature + subTimeStep * temperatureRate);

				currentHeatMap[i][j] = newTemperature;
				//symmetrical top part
				currentHeatMap[i][axisPointNr - 1 - j] = newTemperature;
			}
		}

		std::swap(previousHeatMap, currentHeatMap);
	}
}

float Calculating::getAverageTemperature(float** heatMap) {
	float sumWeigthedTemp = 0;

	int radiusPointNr = geometricProperties->getRadiusPointNr();
	int axisPointNr = geometricProperties->getAxisPointNr();

	float* radiusPoints = geometricProperties->getRadiusPointsPointer();
	float* axisPoints = geometricProperties->getAxisPointsPointer();

	for (int i = 0; i < radiusPointNr - 1; i++) {
		for (int j = 0; j < axisPointNr - 1; j++) {
			float avTemp = (heatMap[i][j] + heatMap[i][j + 1] + heatMap[i + 1][j] + heatMap[i + 1][j + 1]) / 4;
			float body = (PI * (radiusPoints[i + 1] * radiusPoints[i + 1] - radiusPoints[i] * radiusPoints[i]) * (axisPoints[j + 1] - axisPoints[j]));

			sumWeigthedTemp += avTemp * body;
		}
	}

	return sumWeigthedTemp / geometricProperties->getVolume();
}